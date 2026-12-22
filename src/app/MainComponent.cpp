#include "MainComponent.h"
#include "core/LinuxRealtime.h"
#include "core/AudioDeviceStartup.h"
#include "io/VocalPreparation.h"
#include "ui/VocalExportPreparation.h"
#include "hosting/PluginSandboxEligibility.h"
#include "hosting/PluginSandboxProcess.h"
#include "hosting/PluginSandboxRecovery.h"
#include "hosting/PluginStateFingerprint.h"
#include "hosting/ClapPluginFormat.h"
#include "hosting/HostedPluginState.h"
#include "io/DrumMachineKit.h"
#include "io/SamplerSlices.h"
#include "model/Routing.h"
#include "model/MidiTakeBuilder.h"
#include "engine/OutputRouting.h"
#include "ui/AudioSettingsPanel.h"
#include "ui/PluginChainPanel.h"
#include "ui/PluginManagerPanel.h"
#include "ui/PluginBrowserPanel.h"
#include "ui/PluginAddWorkflow.h"
#include "ui/PluginEditorDrops.h"
#include "ui/DesktopWindowOwnership.h"
#include "ui/ModulatorsPanel.h"
#include "ui/MidiMappingsPanel.h"
#include "ui/ClipEditor.h"
#include "ui/AboutPanel.h"
#include "ui/KeyboardShortcutsPanel.h"
#include "ui/MusicalTypingKeys.h"
#include "ui/SettingsPanel.h"
#include "ui/SidebarLayout.h"
#include "ui/TextFit.h"
#include "ui/MixerResponsiveLayout.h"
#include "io/AudioImport.h"
#include "io/AudioFileDrop.h"
#include "io/ProjectBackups.h"
#include "ui/ConfirmFileOverwrite.h"
#include "io/ProjectMedia.h"
#include "io/ProjectVersions.h"
#include "ui/TunerPanel.h"
#include "ui/ScopePanel.h"
#include "ui/CommandPalette.h"
#include "ui/WelcomePanel.h"
#include "ui/ExportOptionsPanel.h"
#include "ui/HardwareInsertPanel.h"
#include "ui/ExportQueuePanel.h"
#include "ui/HardwareBouncePanel.h"
#include "ui/AutoSamplerPanel.h"
#include "ui/ActionButton.h"
#include "ui/SplashScreen.h"
#include "presets/PresetManager.h"
#include "agent/AgentServer.h"
#include "agent/AgentSocket.h"
#include "agent/AgentTools.h"
#include "agent/BundledPluginGuide.h"
#include "dsp/StretchRender.h"
#include "dsp/TempoDetect.h"
#include "core/SampleIO.h"
#include "core/AudioEditOps.h"
#include "io/AutoSamplerRender.h"
#include "ui/theme/Tokens.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "effects/eq/Eq.h"
#include "effects/compressor/Compressor.h"
#include "effects/limiter/Limiter.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    namespace mx = theme::metrics;

    static juce::Rectangle<int> toRect (const ShellRect& r)
    {
        return { r.x, r.y, r.w, r.h };
    }


    // Configure one hosted processor for Dish Soap's stereo main/output path
    // (zero main inputs for instruments) and requested auxiliary buses.
    // setPlayConfigDetails() disables
    // aux buses, so they must be enabled afterwards and before prepareToPlay().
    // This runs on the message thread only.
    // Keeps a processor out of the audio callback while the message thread
    // reconfigures it. suspendProcessing(true) waits for a block in progress
    // to finish (it takes the processor's callback lock, which the engine
    // try-locks around every processBlock) and the engine then skips the
    // processor until the suspension is lifted. Without this, releaseResources
    // / prepareToPlay reallocated buffers the audio thread was still writing.
    struct ScopedProcessingSuspension
    {
        explicit ScopedProcessingSuspension (AudioProcessor& p)
            : processor (p), wasSuspended (p.isSuspended())
        {
            processor.suspendProcessing (true);
        }
        ~ScopedProcessingSuspension() { processor.suspendProcessing (wasSuspended); }

        AudioProcessor& processor;
        const bool wasSuspended;
        JUCE_DECLARE_NON_COPYABLE (ScopedProcessingSuspension)
    };

    static bool prepareHostedPlugin (AudioPluginInstance& instance,
                                     double sampleRate, int blockSize,
                                     bool wantsMidiEffect,
                                     bool wantsSidechain,
                                     const std::vector<int>& outputBuses,
                                     bool forcePrepare)
    {
        if (dynamic_cast<ClapHostChangeSource*> (&instance) != nullptr)
        {
            const bool alreadyPrepared = juce::approximatelyEqual (
                instance.getSampleRate(), sampleRate)
                && instance.getBlockSize() == blockSize;
            if (forcePrepare || ! alreadyPrepared)
            {
                const ScopedProcessingSuspension suspended (instance);
                instance.releaseResources();
                instance.setRateAndBufferSizeDetails (sampleRate, blockSize);
                instance.prepareToPlay (sampleRate, blockSize);
            }
            return wantsSidechain && instance.getBusCount (true) > 1;
        }

        const bool midiEffect = wantsMidiEffect || instance.isMidiEffect();
        auto* sideBus = instance.getBusCount (true) > 1 ? instance.getBus (true, 1)
                                                        : nullptr;
        const bool supportsKey = sideBus != nullptr
            && (sideBus->isLayoutSupported (AudioChannelSet::stereo())
                || sideBus->isLayoutSupported (AudioChannelSet::mono()));
        const bool enableKey = wantsSidechain && supportsKey;
        const bool sidechainEnabled = sideBus != nullptr && sideBus->isEnabled();
        bool outputsMatch = true;
        for (int bus = 1; bus < instance.getBusCount (false); ++bus)
        {
            if (auto* output = instance.getBus (false, bus))
            {
                const bool supported = output->isLayoutSupported (AudioChannelSet::stereo())
                                    || output->isLayoutSupported (AudioChannelSet::mono());
                const bool wanted = supported
                    && std::find (outputBuses.begin(), outputBuses.end(), bus)
                         != outputBuses.end();
                if (output->isEnabled() != wanted)
                    outputsMatch = false;
            }
        }
        if (! forcePrepare && sidechainEnabled == enableKey && outputsMatch
            && (! midiEffect || (instance.getTotalNumInputChannels() == 0
                                 && instance.getTotalNumOutputChannels() == 0)))
            return enableKey && sidechainEnabled;

        const ScopedProcessingSuspension suspended (instance);
        instance.releaseResources();
        const bool instrument = instance.getPluginDescription().isInstrument
            || (instance.acceptsMidi() && instance.getBusCount (true) == 0
                && ! instance.isMidiEffect());
        if (midiEffect)
            instance.setPlayConfigDetails (0, 0, sampleRate, blockSize);
        else
            instance.setPlayConfigDetails (instrument ? 0 : 2, 2, sampleRate, blockSize);

        bool enabled = false;
        if (enableKey)
        {
            enabled = sideBus->setCurrentLayout (AudioChannelSet::stereo());
            if (! enabled)
                enabled = sideBus->setCurrentLayout (AudioChannelSet::mono());
        }

        for (const int busIndex : outputBuses)
            if (busIndex > 0 && busIndex < instance.getBusCount (false))
                if (auto* output = instance.getBus (false, busIndex))
                    if (output->isLayoutSupported (AudioChannelSet::stereo())
                        || output->isLayoutSupported (AudioChannelSet::mono()))
                        if (! output->setCurrentLayout (AudioChannelSet::stereo()))
                            output->setCurrentLayout (AudioChannelSet::mono());

        instance.prepareToPlay (sampleRate, blockSize);
        return enabled;
    }

    static std::vector<int> requestedPluginOutputs (const ProjectModel& model,
                                                     const String& nodeId)
    {
        std::vector<int> buses;
        for (const auto track : model.tracks())
            if (ProjectModel::getTrackPluginRef (track) == nodeId)
            {
                const int bus = ProjectModel::getTrackPluginBus (track);
                if (bus > 0 && std::find (buses.begin(), buses.end(), bus) == buses.end())
                    buses.push_back (bus);
            }
        return buses;
    }

    // Read-only tool windows (tuner, scope, help) do not hold the user in a
    // decision, so agent edits may go on while they are open; every other
    // floating window (Settings, Export...) pauses them.
    static FloatingWindow* markPassiveForAgents (FloatingWindow* window)
    {
        if (window != nullptr)
            window->getProperties().set ("passiveForAgents", true);
        return window;
    }

    // ── Agent access bridge ────────────────────────────────────────────────────
    // Implements the agent tools' host interface over this component and owns
    // the local socket server. Every request runs on the message thread, so
    // tools see and edit the model exactly as the UI does; writes reach the
    // engine through the ordinary ValueTree listener → rebuild path.
    class MainComponent::AgentBridge final : public agent::AgentHost
    {
    public:
        explicit AgentBridge (MainComponent& o)
            : owner (o),
              parameters (std::make_shared<ParameterAccess> (o)),
              server ([this] (const agent::AgentServer::ClientInfo& client,
                              const juce::String& method, const juce::var& params)
                      { return handle (client, method, params); },
                      [this] { clientsChanged(); })
        {
        }

        ~AgentBridge() override
        {
            server.stop();
            parameters->detach();   // undo steps that outlive us become no-ops
        }

        void applySettings()
        {
            const auto level = agent::sanitiseAccessLevel (owner.settings.getAgentAccessLevel());
            server.setAccessLevel (level);
            if (level == agent::AccessLevel::off)
            {
                if (server.isRunning())
                {
                    server.stop();
                    owner.statusLabel.setText ("Agent access is off; agents were disconnected.",
                                               dontSendNotification);
                }
                lastClientCount = 0;
                return;
            }

            if (! server.isRunning())
            {
                const auto started = server.start (agent::defaultSocketFile());
                owner.statusLabel.setText (started.wasOk()
                    ? "Agent access is on (" + describeLevel (level) + "). Agents can connect through dishsoap-mcp."
                    : "Agent access could not start: " + started.getErrorMessage(),
                    dontSendNotification);
            }
        }

        bool isListening() const                 { return server.isRunning(); }
        std::vector<agent::AgentServer::ClientInfo> clients() const { return server.getClients(); }
        void disconnectAll()                     { server.disconnectAll(); }
        agent::AccessLevel level() const         { return server.getAccessLevel(); }

        static juce::String describeLevel (agent::AccessLevel level)
        {
            return level == agent::AccessLevel::readWrite ? "read and edit" : "read only";
        }

        // ── AgentHost ─────────────────────────────────────────────────────────
        ProjectModel& model() override { return owner.model; }

        agent::TransportSnapshot transport() override
        {
            agent::TransportSnapshot t;
            // An analysis render or an export drives the engine too; that is
            // not the user's playback.
            t.busy = rendering ? juce::String ("renderingForAgent")
                   : owner.exporting.load() ? juce::String ("exporting") : juce::String();
            t.playing = owner.engine.isPlaying() && t.busy.isEmpty();
            t.recording = owner.engine.isRecording();
            t.playheadSeconds = owner.engine.getPlayheadSeconds();
            t.loopOn = owner.loopOnCache;
            t.loopStartSeconds = owner.loopStartCache;
            t.loopEndSeconds = owner.loopEndCache;
            t.metronome = owner.engine.getMetronome();
            t.sampleRate = currentSampleRate();
            return t;
        }

        juce::String projectName() override
        {
            return owner.projectFile != File() ? owner.projectFile.getFileNameWithoutExtension()
                                               : juce::String ("Untitled");
        }

        bool hasUnsavedChanges() override
        {
            owner.settleSavePoint();   // an undo just made may have reached the save point
            return owner.projectDirty;
        }

        std::shared_ptr<agent::PluginParameterAccess> pluginParameters() override { return parameters; }

        std::vector<agent::InstalledPlugin> installedPlugins() override
        {
            std::vector<agent::InstalledPlugin> list;
            for (const auto& d : owner.pluginHost.getKnownPlugins().getTypes())
            {
                agent::InstalledPlugin p;
                p.name = d.name;
                p.manufacturer = d.manufacturerName;
                p.format = d.pluginFormatName;
                p.category = d.category;
                p.version = d.version;
                p.identifier = d.createIdentifierString();
                p.instrument = d.isInstrument;
                p.midiEffect = owner.pluginHost.isMidiEffect (d);   // learned when loaded, else the name guess
                p.disabled = ! owner.pluginHost.isPluginEnabled (d);
                list.push_back (std::move (p));
            }
            return list;
        }

        juce::String pluginDescriptionXml (const juce::String& identifier) override
        {
            const auto desc = findDescription (identifier);
            return desc ? PluginHost::descToXml (*desc) : juce::String();
        }

        // Only Dish Soap's own plug-ins are loaded just to be looked at: a
        // third-party plug-in may be one the user runs isolated because it
        // crashes, and this temporary instance would run inside the app.
        std::optional<agent::PluginProbe> probeInstalledPlugin (const juce::String& identifier,
                                                                juce::String& whyNot) override
        {
            const auto desc = findDescription (identifier);
            if (! desc)
            {
                whyNot = "Dish Soap does not know that plug-in; rescan plug-ins.";
                return std::nullopt;
            }
            if (desc->manufacturerName != "Dish Soap" || agent::findBundledPluginGuide (desc->name) == nullptr)
            {
                whyNot = "Only Dish Soap's bundled plug-ins are inspected without inserting them. Insert this "
                         "one (add_plugin), then call get_plugin_info with its pluginId.";
                return std::nullopt;
            }
            if (! owner.pluginHost.isPluginEnabled (*desc))
            {
                whyNot = "'" + desc->name + "' is disabled in Dish Soap's plug-in manager.";
                return std::nullopt;
            }
            auto instance = owner.pluginHost.createInstance (*desc, currentSampleRate(), owner.hostBlockSize);
            if (instance == nullptr)
            {
                whyNot = "'" + desc->name + "' could not be loaded.";
                return std::nullopt;
            }
            agent::PluginProbe probe;
            probe.parameters = ParameterAccess::describe (*instance);
            probe.programs = ParameterAccess::programsOf (*instance);
            probe.midi = PluginHost::traitsOf (*instance);
            return probe;
        }

        // The model listener coalesces edits into a rebuild on the next
        // message-loop pass; run it now so instances exist (or have failed).
        void applyModelChanges() override
        {
            owner.handleUpdateNowIfNeeded();
        }

        LoadedPluginTraits loadedPluginTraits (const juce::String& pluginId) override
        {
            LoadedPluginTraits traits;
            const auto it = owner.instances.find (pluginId);
            if (it != owner.instances.end() && it->second != nullptr)
            {
                traits.reportsMidiEffect = it->second->isMidiEffect();
                traits.acceptsMidi = it->second->acceptsMidi();
                traits.producesMidi = it->second->producesMidi();
            }
            return traits;
        }

        void preservePluginState (const juce::String& pluginId) override
        {
            const auto node = owner.model.getPluginNodeById (pluginId);
            const auto it = owner.instances.find (pluginId);
            if (! node.isValid() || it == owner.instances.end() || it->second == nullptr)
                return;
            juce::MemoryBlock blob;
            it->second->getStateInformation (blob);
            if (blob.isEmpty())
                return;   // keep whatever state the node already holds
            owner.model.setPluginStateBlob (node, blob.toBase64Encoding());
            if (const auto watcher = owner.pluginStateWatchers.find (pluginId);
                watcher != owner.pluginStateWatchers.end())
                watcher->second->rememberState (blob);
        }

        juce::String editBlockReason() override
        {
            if (rendering)
                return "Dish Soap is rendering for an agent; try again when it finishes.";
            if (owner.engine.isRecording() || ! owner.audioTakeTargets.empty())
                return "Dish Soap is recording; changes are refused until recording stops.";
            if (owner.exporting.load() || owner.engine.isRealtimeBounceCapturing())
                return "Dish Soap is exporting or bouncing; try again when it finishes.";
            if (auto* modal = juce::ModalComponentManager::getInstanceWithoutCreating();
                modal != nullptr && modal->getNumModalComponents() > 0)
            {
                // A menu is modal too (JUCE's menu window is a component named
                // "menu"). Say so plainly: one can stay open after the user has
                // switched to another app, where it is easy to miss.
                for (int i = 0; i < modal->getNumModalComponents(); ++i)
                    if (auto* component = modal->getModalComponent (i);
                        component != nullptr && component->getName() == "menu")
                        return "A Dish Soap menu is open; ask the user to close it (Escape, or a click "
                               "elsewhere in Dish Soap), then try again.";
                // Name an alert ("Save project?") so the agent can tell the user.
                if (auto* alert = dynamic_cast<AlertWindow*> (modal->getModalComponent (0));
                    alert != nullptr && alert->getName().isNotEmpty())
                    return "Dish Soap is asking the user \"" + alert->getName()
                         + "\"; try again after they answer.";
                return "Dish Soap is showing a dialog; try again after the user closes it.";
            }
            // Native file choosers are separate processes, not JUCE modals.
            if (owner.openChooser != nullptr && owner.openChooser == owner.chooser.get())
                return "Dish Soap is showing a file chooser; try again after the user closes it.";
            // Settings, Export and the other panels float inside the main
            // window without being modal; the user may be deciding something
            // there that an edit would pull the rug from under.
            for (const auto& window : owner.floatingWindows)
                if (window != nullptr && ! (bool) window->getProperties()["passiveForAgents"])
                    return "Dish Soap is showing its \"" + window->getTitle()
                         + "\" window; try again after the user closes it.";
            return {};
        }

        agent::RenderResult renderForAnalysis (double startSeconds, double lengthSeconds,
                                               const juce::String& soloTrackId) override
        {
            agent::RenderResult result;
            // An analysis of several tracks renders each in turn; once the
            // agent that asked has gone, the rest are not worth rendering.
            const auto abandoned = agent::currentRequestAbandoned();
            const auto clientGone = [abandoned] { return abandoned != nullptr && abandoned->load(); };
            const juce::String goneMessage = "The agent that asked for this analysis disconnected.";
            if (clientGone())
            {
                result.error = goneMessage;
                return result;
            }
            if (owner.engine.isPlaying() || owner.engine.isRecording())
            {
                result.error = "Stop playback and recording before analysing.";
                return result;
            }
            int soloIndex = -1;
            if (soloTrackId.isNotEmpty())
            {
                soloIndex = owner.model.tracks().indexOf (owner.model.getTrackById (soloTrackId));
                if (soloIndex < 0)
                {
                    result.error = "No track has the id '" + soloTrackId + "'.";
                    return result;
                }
            }
            // The same preparation as Export, so the measurement matches what
            // an export of this range would contain.
            if (! owner.prepareVocalRendersForExport() || ! owner.bakeWarpedClips())
            {
                result.error = owner.statusLabel.getText();
                return result;
            }

            const double rate = currentSampleRate();
            const double playhead = owner.engine.getPlayheadSeconds();
            const juce::ScopedValueSetter<bool> busy (rendering, true);
            owner.exporting.store (true);
            // A single track renders the way a stem export isolates it; the
            // project's own solo and mute settings are left alone.
            owner.exportSoloTrack = soloIndex;
            owner.rebuildEngineState();

            AnalysisRenderJob job (owner.engine, rate, owner.hostBlockSize, startSeconds, lengthSeconds,
                                   soloIndex >= 0 ? owner.model.tracks().getChild (soloIndex)[ids::name].toString()
                                                  : juce::String(),
                                   clientGone);
            const bool finished = job.runThread();   // modal progress window, cancellable

            owner.exportSoloTrack = -1;
            owner.exporting.store (false);
            owner.rebuildEngineState();
            owner.engine.seekSeconds (playhead);     // leave the user's transport where it was
            // The render ran through the meters faster than real time; its
            // loudness readings, true-peak hold and clip lights would describe
            // audio nobody heard, so they start afresh.
            owner.engine.resetAllLoudness();
            owner.engine.clearMasterTruePeak();
            owner.engine.clearMasterClipped();
            for (int t = 0; t < owner.model.tracks().getNumChildren(); ++t)
                owner.engine.clearTrackClipped (t);

            if (clientGone())
                result.error = goneMessage;
            else if (! finished || job.cancelled)
                result.error = "The analysis render was cancelled in Dish Soap.";
            else if (job.mix.getNumSamples() == 0 || owner.engine.didOfflineRenderFail())
                result.error = "The offline render failed (a plug-in or audio source could not render).";
            else
            {
                result.audio = std::move (job.mix);
                result.sampleRate = rate;
            }
            return result;
        }

        // ── Save and export, confirmed by the user ──────────────────────────
        // Each request opens something the user has to answer, and Dish Soap
        // is often behind the app the agent runs in. Bring it forward (a
        // window manager that prevents focus stealing marks it as wanting
        // attention instead).
        void bringAppForward()
        {
            if (auto* window = dynamic_cast<DocumentWindow*> (owner.getTopLevelComponent()))
                if (window->isMinimised())
                    window->setMinimised (false);
            if (auto* top = owner.getTopLevelComponent())
                top->toFront (true);
        }

        agent::UserRequest requestSave() override
        {
            bringAppForward();
            const auto id = requests->add ("save", "Waiting for the user to confirm the save.");
            const bool untitled = ! owner.projectFile.existsAsFile();
            auto* w = new AlertWindow ("Save project?",
                juce::String ("A connected agent asks to save ")
                    + (untitled ? juce::String ("this untitled project. You choose where it goes.")
                                : "\"" + owner.projectFile.getFileName() + "\"."),
                MessageBoxIconType::QuestionIcon);
            w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
            w->addButton ("Not now", 0, KeyPress (KeyPress::escapeKey));
            applyAlertActionRole (*w, "Save", ActionRole::primary);
            applyAlertActionRole (*w, "Not now", ActionRole::quiet);
            w->enterModalState (true, ModalCallbackFunction::create (
                [safe = Component::SafePointer<MainComponent> (&owner),
                 log = std::weak_ptr<RequestLog> (requests), id] (int result)
                {
                    auto settle = [log, id] (const juce::String& state, const juce::String& detail,
                                             const juce::String& file)
                    {
                        if (auto target = log.lock())
                            target->settle (id, state, detail, file, {});
                    };
                    if (safe == nullptr)
                        return;
                    if (result != 1)
                    {
                        settle ("cancelled", "The user chose not to save.", {});
                        return;
                    }
                    safe->saveProject (
                        [safe, settle]
                        {
                            settle ("done", "Saved.", safe != nullptr ? safe->projectFile.getFullPathName()
                                                                      : juce::String());
                        },
                        [settle] { settle ("cancelled", "The user closed the Save dialog.", {}); });
                }), true);
            owner.statusLabel.setText ("A connected agent asks to save the project.", dontSendNotification);
            return requests->get (id);
        }

        agent::UserRequest requestExport (const agent::ExportRequest& options) override
        {
            if (options.range == "song" && owner.computeProjectLengthSeconds() <= 0.0)
            {
                agent::UserRequest refused;
                refused.kind = "export";
                refused.state = "failed";
                refused.detail = "The project has no clips, so there is nothing to export.";
                return refused;
            }
            ExportParams params;
            params.useLoopRegion = options.range == "loop";
            params.bitDepth = options.format == "wav32" ? 32
                            : (options.format == "wav16" || options.format == "aiff16") ? 16 : 24;
            params.flac = options.format == "flac";
            params.ogg = options.format == "ogg";
            params.aiff = options.format == "aiff" || options.format == "aiff16";
            params.mp3 = options.format == "mp3";
            params.oggQuality = 10;
            params.normalize = options.normalize;
            params.normalizeMode = options.normalize ? NormalizeMode::truePeak : NormalizeMode::off;
            params.tail = options.tail == "none" ? TailMode::none
                        : options.tail == "fixed" ? TailMode::fixedThree : TailMode::autoDetect;
            params.outRate = options.sampleRate;

            bringAppForward();
            const auto id = requests->add ("export", "Waiting for the user in the Export window.");
            // Settles the request once, however the export ends - including the
            // window simply being closed, which drops the last reference.
            struct Watch
            {
                std::weak_ptr<RequestLog> log;
                juce::String id;
                bool settled = false;
                void settle (const MixExportOutcome& outcome)
                {
                    if (std::exchange (settled, true))
                        return;
                    if (auto target = log.lock())
                        target->settle (id, outcome.state, outcome.detail,
                                          outcome.file != File() ? outcome.file.getFullPathName() : juce::String(),
                                          outcome.truePeakDb);
                }
                ~Watch() { settle ({ "cancelled", "The Export window was closed.", {}, {} }); }
            };
            auto watch = std::make_shared<Watch>();
            watch->log = requests;
            watch->id = id;
            owner.showExportOptions (false, &params,
                                     [watch] (const MixExportOutcome& outcome) { watch->settle (outcome); },
                                     "Export mix (requested by an agent)");
            owner.statusLabel.setText ("A connected agent asks to export the mix.", dontSendNotification);
            return requests->get (id);
        }

        // The user picks the file in the app's own chooser; the agent only
        // says which audio track and where. The import is the user's step.
        agent::UserRequest requestImportAudio (const agent::ImportAudioRequest& request) override
        {
            bringAppForward();
            const auto id = requests->add ("importAudio", "Waiting for the user to choose an audio file.");
            owner.chooser = std::make_unique<FileChooser> ("Choose an audio file (requested by an agent)",
                                                           File::getSpecialLocation (File::userMusicDirectory),
                                                           owner.samples.getWildcardPatterns());
            owner.launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                [safe = Component::SafePointer<MainComponent> (&owner),
                 log = std::weak_ptr<RequestLog> (requests), id, request] (const FileChooser& fc)
                {
                    auto settle = [log, id] (const juce::String& state, const juce::String& detail,
                                             const juce::String& file, const juce::String& clipId)
                    {
                        if (auto target = log.lock())
                            target->settle (id, state, detail, file, {}, clipId);
                    };
                    const auto file = fc.getResult();
                    if (safe == nullptr)
                        return;
                    if (! file.existsAsFile())
                    {
                        settle ("cancelled", "The user closed the file chooser.", {}, {});
                        return;
                    }
                    auto& model = safe->model;
                    const auto track = model.getTrackById (request.trackId);
                    if (! track.isValid() || track[ids::kind].toString() != "audio")
                    {
                        settle ("failed", "The audio track went away before the file was chosen.",
                                file.getFullPathName(), {});
                        return;
                    }
                    juce::StringArray existing;
                    for (const auto clip : track.getChildWithName (ids::Clips))
                        existing.add (clip[ids::id].toString());
                    const int imported = safe->importAudioFiles ({ file.getFullPathName() },
                                                                 model.tracks().indexOf (track),
                                                                 request.startSeconds, "Add audio clip");
                    juce::String clipId;
                    for (const auto clip : track.getChildWithName (ids::Clips))
                        if (! existing.contains (clip[ids::id].toString()))
                            clipId = clip[ids::id].toString();
                    if (imported > 0 && clipId.isNotEmpty())
                        settle ("done", "Imported.", file.getFullPathName(), clipId);
                    else
                        settle ("failed", safe->statusLabel.getText().isNotEmpty()
                                              ? safe->statusLabel.getText()
                                              : juce::String ("The file could not be imported."),
                                file.getFullPathName(), {});
                });
            owner.statusLabel.setText ("A connected agent asks you to choose an audio file to import.",
                                       dontSendNotification);
            return requests->get (id);
        }

        std::vector<agent::UserRequest> userRequests() override
        {
            return { requests->items.rbegin(), requests->items.rend() };
        }

        // Exactly what the transport bar and the ruler do, so the UI, MIDI
        // clock and Link follow.
        juce::String applyTransport (const agent::TransportRequest& r) override
        {
            if (r.positionSeconds)
            {
                if (owner.timeline.onSeek)
                    owner.timeline.onSeek (*r.positionSeconds);
                else
                    owner.engine.seekSeconds (*r.positionSeconds);
            }
            if (r.loopStartSeconds && r.loopEndSeconds)
                owner.timeline.setLoopRegion (r.loopOn.value_or (true), *r.loopStartSeconds, *r.loopEndSeconds);
            else if (r.loopOn)
                owner.timeline.setLoopEnabled (*r.loopOn);
            if (r.metronome)
            {
                owner.engine.setMetronome (*r.metronome);
                owner.transportBar.setMetronome (*r.metronome);
            }
            if (r.play)
            {
                if (*r.play && ! owner.engine.isPlaying() && owner.transportBar.onPlay)
                    owner.transportBar.onPlay();
                else if (! *r.play && owner.engine.isPlaying() && owner.transportBar.onStop)
                    owner.transportBar.onStop();
                if (*r.play && ! owner.engine.isPlaying())
                    return "Playback did not start: " + owner.statusLabel.getText();
            }
            owner.transportBar.setLooping (owner.timeline.isLooping());
            owner.transportBar.setPlaying (owner.engine.isPlaying());
            return {};
        }

        void noteAgentAction (const juce::String& text) override
        {
            owner.statusLabel.setText (text, dontSendNotification);
        }

    private:
        // Save and export requests, newest last. Shared with dialog callbacks
        // through weak references, so a dialog answered after the bridge is
        // gone records nothing.
        struct RequestLog
        {
            std::vector<agent::UserRequest> items;
            int next = 1;

            juce::String add (const juce::String& kind, const juce::String& detail)
            {
                agent::UserRequest r;
                r.id = kind + "-" + juce::String (next++);
                r.kind = kind;
                r.state = "waitingForUser";
                r.detail = detail;
                r.created = juce::Time::getCurrentTime();
                items.push_back (r);
                if (items.size() > 20)
                    items.erase (items.begin());
                return r.id;
            }

            agent::UserRequest get (const juce::String& id) const
            {
                for (const auto& r : items)
                    if (r.id == id)
                        return r;
                return {};
            }

            void settle (const juce::String& id, const juce::String& state, const juce::String& detail,
                         const juce::String& file, std::optional<double> truePeakDb,
                         const juce::String& clipId = {})
            {
                for (auto& r : items)
                    if (r.id == id && r.state == "waitingForUser")
                    {
                        r.state = state;
                        r.detail = detail;
                        r.file = file;
                        r.truePeakDb = truePeakDb;
                        r.clipId = clipId;
                    }
            }
        };

        // Live parameters of hosted plug-ins (and the master strip's native
        // modules, "master:eq" etc.), by id. Writes go through the control
        // instance with a gesture, exactly like a UI edit, so the parameter
        // watchers mirror them into sandboxed workers and mark the project
        // changed.
        class ParameterAccess final : public agent::PluginParameterAccess
        {
        public:
            explicit ParameterAccess (MainComponent& o) : owner (&o) {}
            void detach() noexcept { owner = nullptr; }

            static std::vector<agent::ParameterInfo> describe (juce::AudioProcessor& processor)
            {
                std::vector<agent::ParameterInfo> list;
                const auto& params = processor.getParameters();
                for (int i = 0; i < params.size(); ++i)
                {
                    auto* p = params[i];
                    if (p == nullptr) continue;
                    agent::ParameterInfo info;
                    info.index = i;
                    info.name = p->getName (128);
                    info.text = p->getCurrentValueAsText();
                    info.label = p->getLabel();
                    info.value = p->getValue();
                    info.defaultValue = p->getDefaultValue();
                    info.discrete = p->isDiscrete();
                    info.automatable = p->isAutomatable();
                    const int steps = p->getNumSteps();
                    info.numSteps = steps == juce::AudioProcessor::getDefaultNumParameterSteps() ? 0 : steps;
                    // VST3 MIDI CC stand-ins (2,080 of them) are never listed;
                    // skip asking them for texts.
                    if (! info.name.startsWith ("MIDI CC "))
                    {
                        info.minText = p->getText (0.0f, 64);
                        info.maxText = p->getText (1.0f, 64);
                        info.defaultText = p->getText (info.defaultValue, 64);
                        if (info.discrete && steps > 1 && steps <= 64)
                            info.valueStrings = p->getAllValueStrings();
                        // Hosted VST3 choices often report no value strings
                        // (or no discreteness); list what each step shows.
                        if (info.valueStrings.isEmpty() && info.numSteps > 1 && info.numSteps <= 64)
                            for (int step = 0; step < info.numSteps; ++step)
                                info.valueStrings.add (p->getText ((float) step / (float) (info.numSteps - 1), 64));
                    }
                    list.push_back (std::move (info));
                }
                return list;
            }

            static agent::ProgramInfo programsOf (juce::AudioProcessor& processor)
            {
                agent::ProgramInfo info;
                const int count = juce::jmin (processor.getNumPrograms(), 4096);
                for (int i = 0; i < count; ++i)
                    info.names.add (processor.getProgramName (i));
                // One unnamed program is how "no programs" looks.
                if (count == 1 && info.names[0].trim().isEmpty())
                    info.names.clear();
                info.current = info.names.isEmpty() ? -1 : processor.getCurrentProgram();
                return info;
            }

            std::optional<std::vector<agent::ParameterInfo>> getParameters (const juce::String& id) override
            {
                auto* processor = find (id);
                if (processor == nullptr)
                    return std::nullopt;
                return describe (*processor);
            }

            bool setParameter (const juce::String& id, int index, float value) override
            {
                auto* p = parameter (id, index);
                if (p == nullptr)
                    return false;
                p->beginChangeGesture();
                p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, value));
                p->endChangeGesture();
                return true;
            }

            std::optional<float> valueForText (const juce::String& id, int index,
                                               const juce::String& text) override
            {
                auto* p = parameter (id, index);
                if (p == nullptr)
                    return std::nullopt;
                const auto wanted = text.trim();
                // A stepped parameter: what the plug-in shows for one of its
                // steps wins, digits or not ("1/8.", "Saw", "4"). When the
                // steps are names rather than numbers, anything else is a
                // mistake: a plug-in would map an unknown name to its first
                // step ("1/8D" became "1/1"), so it is refused instead.
                const int steps = p->getNumSteps();
                const bool stepped = steps > 1 && steps <= 128
                                  && (p->isDiscrete() || steps != juce::AudioProcessor::getDefaultNumParameterSteps());
                if (stepped)
                {
                    int numericSteps = 0;
                    for (int step = 0; step < steps; ++step)
                    {
                        const float v = (float) step / (float) (steps - 1);
                        const auto shown = p->getText (v, 128).trim();
                        if (shown.equalsIgnoreCase (wanted))
                            return v;
                        if (isPlainNumber (shown))
                            ++numericSteps;
                    }
                    // Mostly names ("1/8.", "Saw"): not a number to parse.
                    // Mostly numbers, perhaps with an "Off" or "-inf" end:
                    // let the plug-in read it.
                    if (numericSteps * 2 < steps)
                        return std::nullopt;
                }
                if (! wanted.containsAnyOf ("0123456789"))
                {
                    // Some plug-ins parse words ("Off", "-inf"); accept only a
                    // value that reads back as what was asked for.
                    const float v = p->getValueForText (wanted);
                    if (p->getText (v, 128).trim().equalsIgnoreCase (wanted))
                        return v;
                    return std::nullopt;
                }
                return p->getValueForText (wanted);
            }

            juce::String textForValue (const juce::String& id, int index, float value) override
            {
                auto* p = parameter (id, index);
                return p != nullptr ? p->getText (juce::jlimit (0.0f, 1.0f, value), 128) : juce::String();
            }

            juce::String parameterId (const juce::String& id, int index) override
            {
                // The native strip's automation lanes are keyed by this id.
                if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter (id, index)))
                    return withId->paramID;
                return {};
            }

            std::optional<agent::ProgramInfo> getPrograms (const juce::String& id) override
            {
                auto* processor = find (id);
                if (processor == nullptr)
                    return std::nullopt;
                return programsOf (*processor);
            }

            bool setProgram (const juce::String& id, int index) override
            {
                auto* processor = find (id);
                if (processor == nullptr || index < 0 || index >= processor->getNumPrograms())
                    return false;
                // Choosing the program that is already selected must still
                // reload it (undoing any tweaks since), but a plug-in only
                // applies a program when its program number changes.
                if (processor->getCurrentProgram() == index && processor->getNumPrograms() > 1)
                    processor->setCurrentProgram (index == 0 ? 1 : 0);
                processor->setCurrentProgram (index);
                stateChanged (id);
                return true;
            }

            std::optional<juce::MemoryBlock> getState (const juce::String& id) override
            {
                auto* processor = find (id);
                if (processor == nullptr)
                    return std::nullopt;
                juce::MemoryBlock state;
                processor->getStateInformation (state);
                return state;
            }

            bool setState (const juce::String& id, const juce::MemoryBlock& state) override
            {
                auto* processor = find (id);
                if (processor == nullptr || state.isEmpty())
                    return false;
                processor->setStateInformation (state.getData(), (int) state.getSize());
                stateChanged (id);
                return true;
            }

        private:
            // "120", "-10.0 dB", "50 %": a number, optionally with a unit.
            static bool isPlainNumber (const juce::String& text)
            {
                auto t = text.trim().getCharPointer();
                if (*t == '-' || *t == '+') ++t;
                bool digits = false;
                while (juce::CharacterFunctions::isDigit (*t)) { ++t; digits = true; }
                if (*t == '.')
                {
                    ++t;
                    while (juce::CharacterFunctions::isDigit (*t)) { ++t; digits = true; }
                }
                if (! digits)
                    return false;
                while (juce::CharacterFunctions::isWhitespace (*t)) ++t;
                while (! t.isEmpty())
                {
                    if (! (juce::CharacterFunctions::isLetter (*t) || *t == '%' || *t == '/'))
                        return false;
                    ++t;
                }
                return true;
            }

            juce::AudioProcessor* find (const juce::String& id) const
            {
                if (owner == nullptr) return nullptr;
                if (const auto it = owner->instances.find (id);
                    it != owner->instances.end() && it->second != nullptr)
                    return it->second.get();
                // The master strip's native modules use the same keys.
                if (id.startsWith ("master:"))
                    if (const auto it = owner->nativeStripProcessors.find (id);
                        it != owner->nativeStripProcessors.end())
                        return it->second.processor.get();
                return nullptr;
            }

            juce::AudioProcessorParameter* parameter (const juce::String& id, int index) const
            {
                auto* processor = find (id);
                if (processor == nullptr)
                    return nullptr;
                const auto& params = processor->getParameters();
                return index >= 0 && index < params.size() ? params[index] : nullptr;
            }

            // A program or state load is not a parameter gesture: tell the
            // state watcher (which syncs isolated workers and saves the state)
            // and mark the project changed.
            void stateChanged (const juce::String& id)
            {
                if (owner == nullptr) return;
                if (const auto watcher = owner->pluginStateWatchers.find (id);
                    watcher != owner->pluginStateWatchers.end())
                    watcher->second->dirty.store (true, std::memory_order_release);
                owner->setDirty (true);
            }

            MainComponent* owner;
        };

        // Export's render loop behind a cancellable progress window, without
        // writing any file.
        class AnalysisRenderJob final : public juce::ThreadWithProgressWindow
        {
        public:
            AnalysisRenderJob (PlaybackEngine& e, double rate, int block, double start, double length,
                               const juce::String& trackName, std::function<bool()> clientGone)
                : ThreadWithProgressWindow (trackName.isEmpty()
                                                ? juce::String::fromUTF8 ("Analysing the mix for a connected agent…")
                                                : juce::String::fromUTF8 ("Analysing “") + trackName
                                                      + juce::String::fromUTF8 ("” for a connected agent…"),
                                            true, true),
                  engine (e), sampleRate (rate), blockSize (block), startSeconds (start),
                  lengthSeconds (length), requesterGone (std::move (clientGone)) {}

            void run() override
            {
                juce::Thread::sleep (100);   // let an in-flight audio block see the silence flag
                mix = renderProject (engine, sampleRate, blockSize, lengthSeconds, false,
                                     [this] (double p) { setProgress (p); return ! shouldStop(); },
                                     startSeconds, TailMode::none);
                cancelled = shouldStop();
            }

            bool shouldStop() const { return threadShouldExit() || requesterGone(); }

            juce::AudioBuffer<float> mix;
            bool cancelled = false;

        private:
            PlaybackEngine& engine;
            double sampleRate;
            int blockSize;
            double startSeconds, lengthSeconds;
            std::function<bool()> requesterGone;
        };

        std::optional<juce::PluginDescription> findDescription (const juce::String& identifier) const
        {
            for (const auto& d : owner.pluginHost.getKnownPlugins().getTypes())
                if (d.createIdentifierString() == identifier)
                    return d;
            return std::nullopt;
        }

        double currentSampleRate() const
        {
            if (auto* device = owner.deviceManager.getCurrentAudioDevice())
                return device->getCurrentSampleRate();
            return owner.hostSampleRate;
        }

        agent::AgentServer::Reply handle (const agent::AgentServer::ClientInfo& client,
                                          const juce::String& method, const juce::var& params)
        {
            if (method != "callTool")
                return { {}, agent::rpc::methodNotFound, "Unknown method: " + method };

            const auto tool = params.getProperty ("name", juce::var()).toString();
            const auto outcome = agent::callTool (*this, server.getAccessLevel(), tool,
                                                  params.getProperty ("arguments", juce::var()));
            juce::ignoreUnused (client);
            return { agent::Json().set ("ok", outcome.ok)
                                  .set (outcome.ok ? "value" : "error",
                                        outcome.ok ? outcome.value : juce::var (outcome.error)),
                     0, {} };
        }

        void clientsChanged()
        {
            const auto now = server.getClients();
            if (now.size() > lastClientCount && ! now.empty())
                owner.statusLabel.setText ("Agent connected: " + now.back().name + " ("
                                               + describeLevel (server.getAccessLevel()) + ")",
                                           dontSendNotification);
            else if (now.empty() && lastClientCount > 0)
                owner.statusLabel.setText ("Agent disconnected.", dontSendNotification);
            lastClientCount = now.size();
            owner.refreshAgentIndicator();
        }

        MainComponent& owner;
        std::shared_ptr<ParameterAccess> parameters;
        std::shared_ptr<RequestLog> requests = std::make_shared<RequestLog>();
        agent::AgentServer server;
        bool rendering = false;
        size_t lastClientCount = 0;
    };

    void MainComponent::applyAgentAccessSetting()
    {
        if (agentBridge != nullptr && ! startupSmokeMode)
            agentBridge->applySettings();
        refreshAgentIndicator();
    }

    void MainComponent::refreshAgentIndicator()
    {
        const bool listening = agentBridge != nullptr && agentBridge->isListening();
        const auto clients = listening ? agentBridge->clients()
                                       : std::vector<agent::AgentServer::ClientInfo>();
        if (! listening)
        {
            rail.setAgent (false, false, {});
            return;
        }

        StringArray names;
        for (const auto& client : clients)
            names.addIfNotAlreadyThere (client.name);
        const auto level = AgentBridge::describeLevel (agentBridge->level());
        const bool connected = ! clients.empty();

        const auto summary = ! connected ? String ("Agent access on")
                           : clients.size() == 1 ? String ("Agent connected")
                           : String ((int) clients.size()) + " agents connected";
        rail.setAgent (true, connected, summary + ". " + (connected
            ? "Connected: " + names.joinIntoString (", ") + ". Access: " + level + ". Click for options."
            : "Agents on this computer may connect (" + level + "). Click for options."));
    }

    void MainComponent::showAgentIndicatorMenu()
    {
        if (agentBridge == nullptr)
            return;
        const auto clients = agentBridge->clients();
        const auto level = agent::sanitiseAccessLevel (settings.getAgentAccessLevel());

        StringArray names;
        for (const auto& client : clients)
            names.addIfNotAlreadyThere (client.name);

        PopupMenu menu;
        menu.addSectionHeader (clients.empty() ? String ("No agent connected")
                                               : "Connected: " + names.joinIntoString (", "));
        menu.addItem (1, "Disconnect agents", ! clients.empty());
        menu.addSeparator();
        menu.addItem (2, "Allow reading only", true, level == agent::AccessLevel::readOnly);
        menu.addItem (3, "Allow reading and undoable edits", true, level == agent::AccessLevel::readWrite);
        menu.addItem (4, "Turn agent access off");
        menu.addSeparator();
        menu.addItem (5, "Settings...");
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&rail.agentAnchor()),
            [safe = Component::SafePointer<MainComponent> (this)] (int result)
            {
                if (safe == nullptr || result == 0) return;
                if (result == 1 && safe->agentBridge != nullptr)
                    safe->agentBridge->disconnectAll();
                else if (result >= 2 && result <= 4)
                {
                    safe->settings.setAgentAccessLevel (result == 2 ? 1 : result == 3 ? 2 : 0);
                    safe->applyAgentAccessSetting();
                }
                else if (result == 5)
                    safe->openSettings();
            });
    }

    MainComponent::MainComponent (bool startupSmoke)
        : startupSmokeMode (startupSmoke)
    {
        // A sample dragged from the browser onto a plug-in's own editor is
        // handed to the system drag, which reaches inside it.
        plugin_editor_drops::installHandOff (*this, [this] (Point<int> screenPosition)
        {
            return isOverPluginEditor (screenPosition);
        });

        // An isolated plug-in's own editor is a window of the worker process;
        // the computer keyboard keeps playing while it has the keyboard.
        qwertyPlayer.isolatedEditorWindows = [this]
        {
            std::vector<std::uint64_t> windows;
            for (const auto& [nodeId, runtime] : sandboxRuntimes)
                if (runtime.process != nullptr)
                    if (const auto window = runtime.process->getNativeEditorWindow(); window != 0)
                        windows.push_back (window);
            return windows;
        };

        // Apply the saved theme first so everything built below reads the right
        // tokens. (Children re-sync any cached colours via sendLookAndFeelChange
        // once they're all added — see the end of this constructor.)
        // Interface scale, before anything lays out - restoring it afterwards
        // would flash the app at the wrong size on every launch.
        if (const double uiScale = settings.getUiScale(); std::abs (uiScale - 1.0) > 0.001)
            juce::Desktop::getInstance().setGlobalScaleFactor ((float) uiScale);

        // Undo depth. 0 (unlimited) is how the project model sets its history
        // up, so only a chosen limit is applied - and it bounds new edits,
        // never discarding history the user already has when they change the
        // setting.
        if (const int depth = settings.getUndoDepth(); depth > 0)
            model.undo.setMaxNumberOfStoredUnits (depth * 4096, depth);

        // The overlay first: applyTheme reads it, so setting it after would
        // paint one frame of un-adjusted colours.
        theme::colourSafe = settings.getColourSafe();
        theme::applyTheme (static_cast<theme::ThemeId> (settings.getThemeId()));
        if (auto* lf = dynamic_cast<DishSoapLookAndFeel*> (&LookAndFeel::getDefaultLookAndFeel()))
            lf->refreshColours();

        // Restore saved shell panel sizes (0 = collapsed; keep a sane restore width).
        browserW = settings.getBrowserWidth();
        dockH    = juce::jmax (120, settings.getDockHeight());
        if (browserW > 0) browserWPrev = browserW;

        addAndMakeVisible (transportBar);
        addAndMakeVisible (timeline);
        addAndMakeVisible (timelineToolbar);
        timelineToolbar.onToolChange = [this] (int i)
        {
            timeline.setTool (static_cast<TimelineView::Tool> (juce::jlimit (0, 4, i)));
        };
        timelineToolbar.onZoomIn  = [this] { timeline.zoomIn(); };
        timelineToolbar.onMore    = [this] { timeline.showOptionsMenu (&timelineToolbar.moreAnchor()); };
        timeline.onDragModesChanged = [this] { timelineToolbar.setModeSummary (timeline.dragModeSummary()); };
        timelineToolbar.onZoomOut = [this] { timeline.zoomOut(); };
        // The timeline owns the tool; the number keys and the toolbar both set
        // it there, and the toolbar shows whatever it reports.
        timeline.onToolChanged = [this] (TimelineView::Tool tool)
        {
            timelineToolbar.setToolIndex (static_cast<int> (tool));
        };
        // The selection bar: the visible route to what a right-click on a clip offers.
        addChildComponent (selectionBar);
        selectionBar.onEdit      = [this] { timeline.openClipEditor (timeline.primarySelectedClip()); };
        selectionBar.onSplit     = [this]
        {
            timeline.performClipCommand (TimelineView::clipSplitAtPlayhead, timeline.primarySelectedClip());
        };
        selectionBar.onDuplicate = [this] { timeline.duplicateSelectedClip(); };
        selectionBar.onMute      = [this]
        {
            timeline.performClipCommand (TimelineView::clipMute, timeline.primarySelectedClip());
        };
        selectionBar.onDelete    = [this] { timeline.deleteSelectedClip(); };
        selectionBar.onMore      = [this]
        {
            timeline.showClipMenu (timeline.primarySelectedClip(), &selectionBar.moreAnchor());
        };
        selectionBar.onDeselect   = [this] { timeline.clearClipSelection(); refreshSelectionBar(); };
        selectionBar.onClearRange = [this] { timeline.clearTimeRange(); refreshSelectionBar(); };
        addChildComponent (launcher);   // dock tab 2; shown via updateShellVisibility
        addAndMakeVisible (mixer);
        addChildComponent (editor);      // shown in the dock's Piano-roll tab / Edit view
        // After the work surfaces, so the side panel can slide over them on a
        // narrow window (see keepSidePanelAboveWorkspace).
        addAndMakeVisible (browser);

        // Messages appear as a short-lived toast over the workspace.
        addChildComponent (toast);
        statusLabel.onChange = [this] (const String& message) { toast.show (message); };
        toast.onNeedsLayout = [this] { positionToast (shellLayout()); };

        // Shell chrome: view switcher, bottom-dock tabs.
        addAndMakeVisible (rail);
        rail.onMenu = [this] { transportBar.showMenuFor (rail.menuAnchor()); };
        rail.onViewChange = [this] (int i)
        {
            setView (static_cast<ShellView> (i));
            if (static_cast<ShellView> (i) == ShellView::edit)
                syncEditorToSelectedTrack();
        };
        rail.onSidePanel = [this] (int which) { toggleSidePanel (which); };
        rail.onKeys      = [this] (bool on) { setQwertyMode (on); };
        rail.onAgent     = [this] { showAgentIndicatorMenu(); };
        addAndMakeVisible (dockTabs);
        dockTabs.onChange   = [this] (int i)
        {
            if (dockCollapsed)
                setDockCollapsed (false);   // choosing a panel opens the dock to show it
            setBottomTab (i);
            if (i == 1) syncEditorToSelectedTrack();
        };

        // Fold the dock down to its bar and back, so the timeline can have the
        // height when the mixer is not needed.
        addAndMakeVisible (dockCollapseButton);
        dockCollapseButton.onClick = [this] { setDockCollapsed (! dockCollapsed); };

        // The dock comes back as it was left.
        bottomTab = juce::jlimit (0, 2, settings.getDockTab());
        dockSplit = settings.getDockSplit();
        dockTabs.setSelected (bottomTab);
        dockSplitButton.setToggleState (dockSplit, juce::dontSendNotification);
        // Only the state here: the window is still being built, so visibility
        // and layout follow from the first resized().
        dockCollapsed = settings.getDockCollapsed();
        refreshDockCollapseButton();

        // Split toggle: show the mixer and editor side-by-side in the dock
        // instead of tabbing between them (always available in Arrange).
        addAndMakeVisible (dockSplitButton);
        dockSplitButton.setClickingTogglesState (true);
        dockSplitButton.setColour (juce::TextButton::buttonOnColourId, c::accent);
        dockSplitButton.setColour (juce::TextButton::textColourOnId,   c::accentInk);
        dockSplitButton.setTooltip ("Show the mixer and piano roll at the same time");
        dockSplitButton.onClick = [this]
        {
            if (dockCollapsed)
                setDockCollapsed (false);
            setDockSplit (dockSplitButton.getToggleState());
        };

        addAndMakeVisible (dockPanelsButton);
        dockPanelsButton.setTooltip ("Detach or re-dock workspace panels");
        dockPanelsButton.onClick = [this] { showDockPanelsMenu(); };

        // The left column has one explicit context at a time: Sounds or Devices.
        // This avoids vertically competing browsers and restores the chosen
        // context between sessions.
        addChildComponent (inspector);
        inspectorOpen = settings.getInspectorOpen();
        inspectorW    = juce::jlimit (180, 480, settings.getInspectorWidth());
        inspector.getInstance     = [this] (juce::String nodeId) -> juce::AudioPluginInstance*
        {
            auto it = instances.find (nodeId);
            return it != instances.end() ? it->second.get() : nullptr;
        };
        timeline.getPluginProcessor = inspector.getInstance;
        inspector.getNativeProcessor = [this] (ValueTree owner,
                                                ProjectModel::NativeModule module)
            -> AudioProcessor*
        {
            if (auto processor = nativeStripProcessor (owner, module))
                return processor.get();
            return nullptr;
        };
        mixer.getNativeModuleTelemetry = [this] (
            ValueTree owner, ProjectModel::NativeModule module)
            -> MixerView::NativeModuleTelemetry
        {
            MixerView::NativeModuleTelemetry telemetry;
            if (! ProjectModel::getNativeModuleEnabled (owner, module))
                return telemetry;

            const auto processor = nativeStripProcessor (owner, module);
            if (auto* eq = dynamic_cast<EqProcessor*> (processor.get()))
            {
                eq->spectrum().update();
                telemetry.spectrumPoints = (int) telemetry.spectrum.size();
                const auto sampleRate = jmax (1.0, eq->currentSampleRate());
                for (int i = 0; i < telemetry.spectrumPoints; ++i)
                {
                    const auto unit = (double) i
                        / (double) (telemetry.spectrumPoints - 1);
                    const auto frequency = 30.0 * std::pow (18000.0 / 30.0, unit);
                    telemetry.spectrum[(size_t) i]
                        = eq->spectrum().magnitudeForFreq (frequency, sampleRate);

                    double magnitude = 1.0;
                    for (int band = 0; band < eq::kNumBands; ++band)
                    {
                        dsp::Biquad filter;
                        const auto gain = eq->bandGain (band) + eq->bandDynamicGain (band);
                        switch (eq->bandType (band))
                        {
                            case eq::BandType::lowShelf:
                                filter.makeLowShelf (sampleRate, eq->bandFreq (band), gain); break;
                            case eq::BandType::peak:
                                filter.makePeak (sampleRate, eq->bandFreq (band),
                                                 eq->bandQ (band), gain); break;
                            case eq::BandType::notch:
                                filter.makeNotch (sampleRate, eq->bandFreq (band),
                                                  eq->bandQ (band)); break;
                            case eq::BandType::highShelf:
                                filter.makeHighShelf (sampleRate, eq->bandFreq (band), gain); break;
                        }
                        magnitude *= filter.magnitude (frequency, sampleRate);
                    }
                    if (eq->hpFreq() > 20.5f)
                    {
                        dsp::Biquad highPass;
                        highPass.makeHighpass (sampleRate, eq->hpFreq(), 0.707f);
                        const auto value = highPass.magnitude (frequency, sampleRate);
                        magnitude *= eq->hpSteep() ? value * value : value;
                    }
                    if (eq->lpFreq() < 19900.0f)
                    {
                        dsp::Biquad lowPass;
                        lowPass.makeLowpass (sampleRate, eq->lpFreq(), 0.707f);
                        const auto value = lowPass.magnitude (frequency, sampleRate);
                        magnitude *= eq->lpSteep() ? value * value : value;
                    }
                    const auto responseDb = Decibels::gainToDecibels (
                        (float) magnitude, -18.0f);
                    telemetry.response[(size_t) i]
                        = jlimit (0.0f, 1.0f, (responseDb + 18.0f) / 36.0f);
                }
            }
            else if (auto* compressor = dynamic_cast<CompressorProcessor*> (processor.get()))
            {
                telemetry.gainReductionDb
                    = compressor->uiGrDb.load (std::memory_order_relaxed);
                if (const auto* threshold
                        = compressor->getState().getRawParameterValue ("threshold"))
                    telemetry.thresholdDb = threshold->load (std::memory_order_relaxed);
                if (const auto* ratio = compressor->getState().getRawParameterValue ("ratio"))
                    telemetry.ratio = ratio->load (std::memory_order_relaxed);
                const int last = (compressor->scopeWrite.load (std::memory_order_relaxed)
                                  + CompressorProcessor::scopeN - 1)
                                 % CompressorProcessor::scopeN;
                telemetry.inputLevel = compressor->scopeIn[(size_t) last].load (
                    std::memory_order_relaxed);
                telemetry.outputLevel = compressor->scopeOut[(size_t) last].load (
                    std::memory_order_relaxed);
            }
            else if (auto* limiter = dynamic_cast<LimiterProcessor*> (processor.get()))
            {
                telemetry.gainReductionDb
                    = limiter->uiGrDb.load (std::memory_order_relaxed);
                const int last = (limiter->scopeWrite.load (std::memory_order_relaxed)
                                  + LimiterProcessor::scopeN - 1)
                                 % LimiterProcessor::scopeN;
                telemetry.inputLevel = limiter->scopeIn[(size_t) last].load (
                    std::memory_order_relaxed);
                telemetry.outputLevel = limiter->scopeOut[(size_t) last].load (
                    std::memory_order_relaxed);
            }
            return telemetry;
        };
        inspector.onOpenEditor    = [this] (juce::String nodeId) { openPluginEditor (nodeId); };
        inspector.onOpenNativeModuleWindow = [this] (juce::ValueTree owner,
                                                     ProjectModel::NativeModule module)
        {
            openNativeModuleWindow (owner, module);
        };
        inspector.onAutomateParameter = [this] (juce::String nodeId, int parameterIndex)
        {
            // A plugin node lives in its track's chain, so the owning track is
            // the chain's parent. Bus/return/master chains resolve the same way.
            auto node = model.getPluginNodeById (nodeId);
            auto owner = node.getParent().getParent();
            if (! node.isValid() || ! owner.isValid())
                return;

            model.undo.beginNewTransaction ("Automate parameter");
            const auto ref = ProjectModel::pluginParameterLaneId (nodeId, parameterIndex);
            model.getOrCreateLane (owner, ref);
            timeline.showAutomationLane (owner, ref);
            statusLabel.setText ("Automation lane ready on "
                                     + owner[ids::name].toString() + ".",
                                 juce::dontSendNotification);
        };
        inspector.onNativeEditorStateChanged = [this]
        {
            capturePluginStates();
            setDirty (true);
        };
        inspector.onManagePlugins = [this] { openPluginManager(); };
        inspector.onPluginPicked = [this] (juce::ValueTree track, juce::String slot,
                                            const juce::PluginDescription& description,
                                            std::function<void()> afterAdd)
        {
            addPluginWithReplacementGuard (model, settings, track, description,
                                           std::move (slot), std::move (afterAdd),
                                           [this] (ValueTree node) { settleNewPluginPlacement (node); });
        };
        inspector.onPluginDropped = [this] (juce::ValueTree track,
                                             const juce::PluginDescription& description)
        {
            addPluginWithReplacementGuard (
                model, settings, track, description, pluginHost.slotFor (description), {},
                [this] (ValueTree node) { settleNewPluginPlacement (node); });
        };
        inspector.onPresetDropped = [this] (juce::ValueTree track, juce::File presetFile)
        {
            loadPresetOntoTrack (track, presetFile);
        };
        inspector.onOpenHardwareInsert = [this] (juce::ValueTree track)
        {
            openHardwareInsertDialog (track);
        };
        engine.setExternalMidiSink (&externalMidiOutput);

        // Draggable dividers. Drag resizes; double-click collapses/restores.
        addAndMakeVisible (browserResizer);
        addAndMakeVisible (dockResizer);
        addAndMakeVisible (dockSplitResizer);
        browserResizer.onDrag   = [this] (int d)
        {
            // Devices can be showing at its own width while Sounds is closed.
            const int shown = browserW > 0 ? browserW : inspectorW;
            browserW = juce::jlimit (mx::sidePanelMin, mx::sidePanelMax, shown + d);
            resized();
        };
        dockResizer.onDrag = [this] (int d)
        {
            const int minimum = mixer_layout::minimumDockHeight (
                (dockSplit || bottomTab == 0) && ! isDockPanelDetached (0));
            dockH = juce::jlimit (minimum, juce::jmax (minimum, getHeight() - 220), dockH - d);
            resized();
        };
        dockSplitResizer.onDrag = [this] (int d) { dockMixerW = juce::jlimit (160, juce::jmax (160, lastDockBodyW - 160), dockMixerW + d); resized(); };
        browserResizer.onToggle = [this] { if (browserW > 0) { browserWPrev = browserW; browserW = 0; } else browserW = browserWPrev; resized(); savePanelSizes(); };
        browserResizer.onRelease = dockResizer.onRelease = [this] { savePanelSizes(); };

        // ── MIDI input: keyboard widget + every connected controller ──────────
        keyboardState.addListener (this);
        refreshMidiInputs();                                   // enable all present now
        refreshMidiClockOutput();
        refreshMidiClockInput();
        refreshControlSurface();
        deviceManager.addMidiInputDeviceCallback ({}, this);   // "" = all enabled
        // Hot-plug: when the OS device list changes, enable any new controllers
        // so they work without an app restart.
        midiDeviceConnection = juce::MidiDeviceListConnection::make ([safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            juce::MessageManager::callAsync ([safe]
            {
                if (safe == nullptr) return;
                safe->refreshMidiInputs();
                safe->refreshMidiClockOutput();
                safe->refreshMidiClockInput();
                safe->refreshControlSurface();
            });
        });

        timeline.onOpenMidiClip = [this] (juce::ValueTree clip) { showEditor (clip); };
        timeline.onOpenAudioClip = [this] (juce::ValueTree clip) { openAudioClipEditor (clip); };
        timeline.onChopAudioClip = [this] (juce::ValueTree clip) { openSliceEditorForClip (clip); };
        browser.onChopFile = [this] (juce::File file) { openSliceEditorForFile (file); };
        timeline.onOpenExternal  = [this] (juce::ValueTree clip) { sendClipToAudioEditor (clip); };
        timeline.onDetectTempo   = [this] (juce::ValueTree clip) { detectTempoFromClip (clip); };
        timeline.warpStatusFor   = [this] (const juce::ValueTree& clip)
                                   { return (int) warpStatusForClip (clip); };
        timeline.sessionOwnsTrack = [this] (int t) { return engine.getLauncherPlaying (t) >= 0; };
        editor.onClose = [this] { hideEditor(); };
        editor.onBeforeStepRecordToggle = [this] { drainRetrospectiveEvents(); };
        editor.onPreviewNote = [this] (int note, float velocity)
        {
            engine.pushLiveEvent (note, velocity, true);
            // SafePointer: the 180ms note-off can outlive the component at quit.
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (180,
                [safe, note]
                { if (safe != nullptr) safe->engine.pushLiveEvent (note, 0.0f, false); });
        };

        // Browser: audition through the engine's preview voice.
        browser.onAudition = [this] (juce::File file)
        {
            auto sample = loadSampleWithProgress (
                file.getFullPathName(), file, "Preparing preview");

            // Tempo-synced audition: play the loop at the PROJECT's tempo, so
            // "does this fit" is a question you can answer by listening rather
            // than by importing it first. Only when the file's own tempo is
            // clear from its length - guessing wrong here would make a good
            // loop sound broken.
            double speed = 1.0;
            if (sample != nullptr && browser.isTempoSyncedPreview())
                if (const auto t = audioedit::guessTempoFromLength (sample->lengthSeconds);
                    t.isConfident && t.bpm > 0.0)
                    speed = model.getBpm() / t.bpm;

            engine.startPreview (std::move (sample), speed);
        };
        browser.onStopAudition = [this] { engine.stopPreview(); };
        browser.onPreviewVolume = [this] (float g) { engine.setPreviewGain (g); };

        // Timeline drop targets.
        timeline.onFileDropped = [this] (juce::File file, int trackIdx, double t)
        {
            engine.stopPreview();
            auto track = model.tracks().getChild (trackIdx);
            if (! track.isValid() || track[ids::kind].toString() != "audio")
                return;
            importAudioFiles ({ file.getFullPathName() }, trackIdx, t, "Drop audio file");
        };
        timeline.onExternalFilesDropped = [this] (juce::StringArray paths, int trackIdx, double t)
        {
            engine.stopPreview();
            importAudioFiles (paths, trackIdx, t,
                              paths.size() > 1 ? "Drop audio files" : "Drop audio file");
        };
        // Dragging a timeline clip onto the LAUNCHER grid stashes it (the clip
        // springs back — stashing never moves the original).
        timeline.isOverTray = [this] (juce::Point<int> screenPos)
        {
            return launcher.isVisible()
                && launcher.getScreenBounds().contains (screenPos);
        };

        mixer.setEngineProbe (&engine);
        mixer.onSelectTrack = [this] (juce::ValueTree track) { selectTrackFromMixer (track); };
        mixer.setSections (settings.getMixerShowsSends(), settings.getMixerShowsInputOutput());
        mixer.onSectionsChanged = [this] (bool sends, bool inputOutput)
        {
            settings.setMixerSections (sends, inputOutput);
        };
        mixer.onOpenPluginEditor = [this] (juce::String nodeId) { openPluginEditor (nodeId); };
        mixer.onChooseInstrument = [this] (juce::ValueTree track)
        {
            focusDevicesForTrack (track);
            inspector.showPluginCatalogue (pluginslot::instrument);
        };

        // One delete path for both surfaces: the timeline owns the prompt, so
        // the wording and the undo name cannot differ between them.
        mixer.onDeleteTrack = [this] (juce::ValueTree track) { timeline.confirmDeleteTrack (track); };
        mixer.onOpenModulation = [this] (juce::ValueTree track) { openModulationDialog (track); };
        mixer.onSaveStripPreset = [this] (juce::ValueTree track) { saveStripPreset (track); };
        mixer.onLoadStripPreset = [this] (juce::ValueTree track) { loadStripPreset (track); };

        // Meter tap point (post/pre-fader) is engine state, not project state:
        // it is a way of LOOKING at the mix, so it does not dirty the project.
        mixer.onPreFaderMetering = [this] (bool pre) { engine.setPreFaderMetering (pre); };
        mixer.onMonitorMono = [this] (bool on)  { engine.setMonitorMono (on); };
        mixer.onMonitorDim  = [this] (bool on)  { engine.setMonitorDim (on); };
        mixer.onMonitorSolo = [this] (int side) { engine.setMonitorSolo (side); };
        mixer.onMonitorHeadphones = [this] (bool on)
        {
            settings.setMonitorUseHeadphones (on);
            updateMonitorRouting();
            updateCueRouting();
        };
        mixer.onMonitorReference = [this] (bool on)
        {
            settings.setMonitorReferenceEnabled (on);
            updateMonitorRouting();
        };

        mixer.onOpenPluginChain = [this] (juce::ValueTree track)
        {
            focusDevicesForTrack (track);
        };
        mixer.getInputChannels = [this] { return activeInputChannels(); };
        mixer.getMidiOutputs = [] ()
        {
            std::vector<MixerView::MidiOutputInfo> result;
            for (const auto& info : juce::MidiOutput::getAvailableDevices())
                result.push_back ({ info.identifier, info.name });
            return result;
        };
        mixer.onOpenMasterChain = [this] { focusDevicesForMaster(); };
        mixer.onOpenMasterNativeModule = [this] (ProjectModel::NativeModule module)
        {
            openNativeModuleWindow (model.master(), module);
        };
        mixer.onClearTrackClip = [this] (int trackIndex)
        {
            if (trackIndex < 0)
            {
                engine.clearMasterClipped();
                // The true-peak hold is the same kind of sticky warning, so it
                // clears with the same click rather than needing its own.
                engine.clearMasterTruePeak();
            }
            else
            {
                engine.clearTrackClipped (trackIndex);
            }
        };
        mixer.onResetLoudness = [this] { engine.resetProgramLoudness(); };
        mixer.onLoadPreset = [this] (juce::ValueTree track, juce::File presetFile)
        {
            loadPresetOntoTrack (track, presetFile);
        };
        mixer.onAddTrack = [this] (juce::String kind)
        {
            model.undo.beginNewTransaction ("Add track");
            // Numbered within its kind: the first return is "Return 1", not
            // "Return 9" because eight other tracks exist.
            const juce::String trackKind = kind == "audio" || kind.isEmpty() ? "audio" : kind;
            int sameKind = 0;
            for (const auto existing : model.tracks())
                if (existing[ids::kind].toString() == trackKind)
                    ++sameKind;
            const auto n = juce::String (sameKind + 1);
            if (kind == "bus")         model.addBusTrack ("Bus " + n);
            else if (kind == "return") model.addReturnTrack ("Return " + n);
            else if (kind == "vca")    model.addVcaTrack ("VCA " + n);
            else if (kind == "folder") model.addFolderTrack ("Folder " + n);
            else if (kind == "midi")   model.addMidiTrack ("MIDI " + n);
            else                       model.addAudioTrack ("Track " + n);
        };
        timeline.onAddTrack = mixer.onAddTrack;   // right-click empty timeline → add track

        // Track templates, implemented as "new track + channel strip". The
        // strip preset already carries everything a track template would, so
        // this reuses it rather than adding a second thing to save and explain.
        timeline.onAddTrackFromStrip = [this] (juce::String kind)
        {
            chooser = std::make_unique<FileChooser> ("Channel strip for the new track",
                                                     stripPresetFolder(), "*.dishsoapstrip");
            launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                [this, kind] (const FileChooser& fc)
                {
                    const auto file = fc.getResult();
                    if (! file.existsAsFile())
                        return;

                    auto xml = juce::XmlDocument::parse (file);
                    auto strip = xml != nullptr ? juce::ValueTree::fromXml (*xml) : juce::ValueTree();
                    if (! strip.isValid() || ! strip.hasType ("StripPreset"))
                    {
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "Load failed", file.getFileName() + " isn't a Dish Soap channel strip.");
                        return;
                    }

                    // One undo step for the whole thing: an "add track" the user
                    // has to undo twice is a bug, not a feature.
                    model.undo.beginNewTransaction ("Add track from strip");
                    const auto name = file.getFileNameWithoutExtension();
                    auto track = kind == "midi" ? model.addMidiTrack (name)
                                                : model.addAudioTrack (name);
                    model.applyStripState (track, strip);
                    syncPluginInstances();
                    rebuildEngineState();
                    statusLabel.setText ("Added \"" + name + "\" from a channel strip.",
                                         juce::dontSendNotification);
                });
        };
        timeline.onStatus = [this] (juce::String msg)
        {
            statusLabel.setText (msg, juce::dontSendNotification);
        };
        timeline.onFollowModeChanged = [this] (int mode)
        {
            settings.setTimelineFollowMode (mode);
            statusLabel.setText ("Playhead follow: "
                + follow_playhead::name (static_cast<follow_playhead::Mode> (mode)),
                juce::dontSendNotification);
        };
        timeline.setFollowMode (static_cast<TimelineView::FollowMode> (
            settings.getTimelineFollowMode()));

        timeline.onFlattenTrack = [this] (juce::ValueTree track) { flattenTrack (track); };
        timeline.onAutoSampleTrack = [this] (juce::ValueTree track) { showAutoSamplerSetup (track); };
        timeline.onConsolidate  = [this] { consolidateSelection(); };
        timeline.onBounceSelection = [this] { bounceSelectionInPlace(); };

        // Decoded audio for zero-cross trim snapping. Returns nullptr for MIDI
        // clips and anything not loaded, which the timeline treats as "no snap".
        timeline.sampleForClip = [this] (const juce::ValueTree& clip)
            -> std::shared_ptr<const LoadedSample>
        {
            auto src = model.getSourceById (clip[ids::contentRef]);
            if (! src.isValid() || src[ids::type].toString() != "audio")
                return nullptr;
            return samples.getIfLoaded (src[ids::id].toString());
        };
        timeline.onOpenModulation = [this] (juce::ValueTree track) { openModulationDialog (track); };
        timeline.onStashClip = [this] (juce::ValueTree clip)
        {
            // Into the DUMPSTER. If the drop happened over a compatible grid
            // cell, land exactly there; otherwise fall back to the clip's own
            // track column, first free scene row.
            auto track = clip.getParent().getParent();
            auto src   = model.getSourceById (clip[ids::contentRef].toString());
            const auto srcType = src.isValid() ? src[ids::type].toString()
                                               : juce::String ("audio");

            juce::String cellTrackId;
            int cellScene = -1;
            const auto mouse = juce::Desktop::getInstance().getMainMouseSource()
                                   .getScreenPosition().roundToInt();
            const bool onCell = launcher.isVisible()
                             && launcher.cellForScreen (mouse, srcType, cellTrackId, cellScene);

            const auto trackId = onCell ? cellTrackId : track[ids::id].toString();
            const int  scene   = onCell ? cellScene   : model.firstFreeScene (trackId);

            model.undo.beginNewTransaction ("Add to Dumpster");
            model.addLauncherSlot (clip, trackId, scene);
            if (dockCollapsed)
                setDockCollapsed (false);
            if (dockSplit && ! isDockPanelDetached (2))
                setDockSplit (false);
            setBottomTab (2);   // show it land in the grid
        };

        // Dumpster → engine: launches ride the quantum clock, so start the
        // transport if it isn't already rolling.
        launcher.onLaunch = [this] (int t, int scene)
        {
            engine.launchSlot (t, scene);
            if (! engine.isPlaying())
            {
                if (settings.getMidiClockInputEnabled())
                {
                    statusLabel.setText (
                        "Launcher queued - waiting for the external MIDI transport.",
                        dontSendNotification);
                    return;
                }
                engine.play();
                publishMidiClockTransport();
                publishAbletonLinkTransport();
            }
        };
        launcher.onStopTrack = [this] (int t) { engine.stopLauncherTrack (t); };
        launcher.onStopAll   = [this]        { engine.stopAllLauncher(); };
        launcher.onCaptureToggle = [this]    { toggleLauncherCapture(); };
        launcher.onQuantumChanged = [this] (int q) { engine.setLaunchQuantum (q); };

        // Double-click an empty MIDI cell: a fresh one-bar looping clip, opened
        // straight in the piano roll to draw into.
        launcher.onCreateMidiSlot = [this] (juce::String trackId, int scene)
        {
            model.undo.beginNewTransaction ("New Dumpster clip");
            const double barSec = model.beatSpanToSeconds (
                0.0, model.timeSignatureMap().quartersPerBarAt (0.0));
            auto slot = model.addLauncherSlotRaw (trackId, scene, model.addMidiSource(),
                                                  "MIDI clip", barSec);
            showEditor (slot);
        };

        // Double-click a loaded MIDI cell: edit its notes (edits propagate to
        // every linked copy, timeline included — shared Source).
        launcher.onEditSlot = [this] (juce::ValueTree slot) { showEditor (slot); };

        // Browser audio file dropped on an audio-column cell.
        launcher.onFileDroppedOnCell = [this] (juce::File file, juce::String trackId, int scene)
        {
            // Prepare before touching the project, matching the multi-file path.
            // The file-path key also reuses a browser audition of the same file.
            auto sample = loadSampleWithProgress (
                file.getFullPathName(), file, "Adding to Dumpster");
            if (sample == nullptr || sample->sampleRate <= 0.0
                || sample->lengthSeconds <= 1.0e-4)
            {
                statusLabel.setText ("That file is not readable audio.", dontSendNotification);
                return;
            }
            model.undo.beginNewTransaction ("Add to Dumpster");
            const auto srcId = model.addAudioSource (file);
            samples.adopt (srcId, sample);
            model.addLauncherSlotRaw (trackId, scene, srcId,
                                      file.getFileNameWithoutExtension(), sample->lengthSeconds);
        };
        launcher.onExternalFilesDroppedOnCells =
            [this] (juce::StringArray paths, juce::String trackId, int firstScene)
        {
            engine.stopPreview();

            // Same rule as the timeline: decode on a worker, then adopt here.
            const auto accepted = audio_file_drop::acceptedFiles (paths);
            if (accepted.isEmpty())
            {
                statusLabel.setText ("No readable audio files were dropped.",
                                     juce::dontSendNotification);
                return;
            }
            std::vector<audio_import::Request> requests;
            for (const auto& path : accepted)
                requests.push_back ({ juce::File (path), {} });

            audio_import::Job job (std::move (requests), samples.getConfig());
            const bool completed = job.runThread();
            auto items = job.takeItems();
            if (! completed || job.wasCancelled())
            {
                statusLabel.setText ("Import cancelled - nothing was added.",
                                     juce::dontSendNotification);
                return;
            }

            model.undo.beginNewTransaction (paths.size() > 1 ? "Drop audio into Dumpster"
                                                              : "Add to Dumpster");
            int added = 0, failed = 0;
            for (auto& item : items)
            {
                if (! item.ok() || item.sample->sampleRate <= 0.0)
                {
                    ++failed;
                    continue;
                }
                const auto sourceId = model.addAudioSource (item.file);
                samples.adopt (sourceId, item.sample);
                model.addLauncherSlotRaw (
                    trackId, firstScene + added, sourceId,
                    item.file.getFileNameWithoutExtension(), item.sample->lengthSeconds);
                ++added;
            }
            if (added > 0 && projectFile != juce::File())
                model.collectMediaInto (projectFile.getParentDirectory());
            statusLabel.setText (
                added == 0 ? "No readable audio files were dropped."
                           : "Loaded " + juce::String (added)
                             + (added == 1 ? " Dumpster cell." : " consecutive Dumpster cells.")
                             + (failed > 0 ? " " + juce::String (failed)
                                             + (failed == 1 ? " file couldn't be read."
                                                            : " files couldn't be read.")
                                           : juce::String()),
                juce::dontSendNotification);
        };

        // Launcher cell dragged onto the timeline: place a linked clone
        // (Alt = independent copy), matching the old tray semantics.
        timeline.onLauncherDropped = [this] (juce::String slotId, int trackIdx,
                                             double t, bool alt)
        {
            for (auto slot : model.clipLauncher())
                if (slot[ids::id].toString() == slotId)
                {
                    auto track = model.tracks().getChild (trackIdx);
                    if (! track.isValid()) return;
                    model.undo.beginNewTransaction (alt ? "Place launcher clip (copy)"
                                                        : "Place launcher clip");
                    model.placeLauncherSlot (slot, track, t, ! alt);
                    return;
                }
        };
        statusLabel.setText (juce::String::fromUTF8 ("Starting audio\xE2\x80\xA6"), dontSendNotification);

        // ── Wire the transport bar to engine + model ──────────────────────────
        transportBar.onPlay        = [this]
        {
            if (settings.getMidiClockInputEnabled())
            {
                statusLabel.setText ("Waiting for the external MIDI transport.",
                                     dontSendNotification);
                return;
            }
            // Commit any Step input that arrived just before Play, then release
            // its chord latch. While transport runs, incoming MIDI belongs to
            // live play/record only and must not also create Step notes.
            drainRetrospectiveEvents();
            editor.cancelStepRecordChord();
            // A cancelled project-open preload leaves its uncached clips silent,
            // never synchronously decoded by snapshot construction. Play is the
            // natural explicit retry point.
            if (preloadProjectAudio ("Preparing playback"))
            {
                rebuildEngineState();
                startWarpBake();
            }
            engine.play();
            publishMidiClockTransport();
            publishAbletonLinkTransport();
        };
        transportBar.onStop        = [this]
        {
            if (engine.isRecording())
                stopRecordingAndPlaceTake();
            engine.stop();
            externalClockTransportRunning = false;
            externalMtcRunning = false;
            externalMachineTransportRunning = false;
            publishMidiClockTransport();
            publishAbletonLinkTransport();
        };
        transportBar.onRecord      = [this] { toggleRecord(); };
        transportBar.onPanic       = [this] { panic(); };
        transportBar.onBackToArrangement = [this] { engine.stopAllLauncher(); };
        transportBar.onSkipBack    = [this]
        {
            // Previous marker before the playhead, else the start.
            const double t = engine.getPlayheadSeconds();
            double target = 0.0;
            for (const auto m : model.markers())
            {
                const double mt = model.markerTimeSeconds (m);
                if (mt < t - 0.02 && mt > target)
                    target = mt;
            }
            engine.seekSeconds (target);
            const auto tempo = model.tempoMap();
            midiClockOutput.requestLocate (target, tempo.toQuarters (target));
        };
        transportBar.onSkipForward = [this]
        {
            // Next marker after the playhead, else the end of the arrangement.
            const double t = engine.getPlayheadSeconds();
            double target = -1.0, best = 1.0e18;
            for (const auto m : model.markers())
            {
                const double mt = model.markerTimeSeconds (m);
                if (mt > t + 0.02 && mt < best) { best = mt; target = mt; }
            }
            if (target < 0.0)
                target = computeProjectLengthSeconds();   // no marker ahead → song end
            engine.seekSeconds (target);
            const auto tempo = model.tempoMap();
            midiClockOutput.requestLocate (target, tempo.toQuarters (target));
        };
        transportBar.onLoadAudio   = [this] { loadAudioFileInteractive(); };
        transportBar.onChopAudioFile = [this] { chopAudioFileInteractive(); };
        transportBar.onSaveProject = [this] { saveProject(); };
        transportBar.onSaveProjectAs = [this] { saveProjectInteractive(); };
        transportBar.onOpenProject = [this] { openProjectInteractive(); };

        // Open Recent. The list is supplied when the menu opens, so it can
        // never be stale; an empty path is the "Clear menu" item.
        transportBar.recentProjectsFn = [this] { return settings.getRecentProjects(); };
        transportBar.onOpenRecent = [this] (juce::String path)
        {
            if (path.isEmpty()) { settings.clearRecentProjects(); return; }

            const juce::File file (path);
            if (! file.existsAsFile())
            {
                statusLabel.setText ("That project has moved or been deleted.",
                                     juce::dontSendNotification);
                return;
            }
            // Same unsaved-changes gate as any other open - a recent-file click
            // must not be the one path that quietly discards work.
            Component::SafePointer<MainComponent> safe (this);
            confirmDiscardChanges ([safe, file]
                                   {
                                       if (safe != nullptr) safe->openProjectFile (file);
                                   },
                                   "Save your changes before opening another project?");
        };
        transportBar.onExport      = [this]
        {
            // Format/range/tail/normalize all live in the options sheet now.
            PopupMenu menu;
            menu.addItem (1, "Export mix...");
            menu.addItem (2, "Export stems...");
            menu.addItem (3, "Hardware bounce (real time)...");
            menu.addSeparator();
            const int pendingExports = (int) std::count_if (exportQueue.begin(), exportQueue.end(),
                [] (const auto& task) { return task.status == ExportQueueStatus::pending; });
            menu.addItem (4, "Export queue... (" + String (pendingExports) + " pending)");
            menu.showMenuAsync (PopupMenu::Options(),
                [this] (int r)
                {
                    if (r == 1)      showExportOptions (false);
                    else if (r == 2) showExportOptions (true);
                    else if (r == 3) showHardwareBounceOptions();
                    else if (r == 4) showExportQueue();
                });
        };
        transportBar.onExportMidi  = [this] { exportMidiInteractive(); };
        transportBar.onImportDawProject = [this] { importDawProjectInteractive(); };
        transportBar.onExportDawProject = [this] { exportDawProjectInteractive(); };
        transportBar.onArchiveUnusedMedia = [this] { archiveUnusedProjectMedia(); };
        transportBar.canArchiveUnusedMediaFn = [this]
        {
            return projectFile.existsAsFile() && ! engine.isRecording()
                && audioTakeTargets.empty() && ! exporting.load()
                && ! engine.isRealtimeBounceCapturing();
        };
        transportBar.onProjectMetadata = [this] { editProjectMetadata(); };
        transportBar.onSaveVersion = [this] { saveVersionSnapshot(); };
        transportBar.onOpenVersion = [this] { openVersionSnapshot(); };
        transportBar.canSaveVersionFn = [this] { return projectFile.existsAsFile(); };
        transportBar.canOpenVersionFn = [this]
        {
            return projectFile.existsAsFile()
                && ! project_versions::list (projectFile).isEmpty();
        };
        transportBar.onPunchToggled = [this] (bool on)
        {
            punchEnabled = on;
            engine.setPunch (on && loopOnCache, loopStartCache, loopEndCache);
            statusLabel.setText (on ? "Punch on: recording will only capture inside the loop region."
                                    : "Punch off.", dontSendNotification);
        };
        transportBar.onMidiRecordMode = [this] (int mode)
        {
            midiRecordMode = mode;
            statusLabel.setText (mode == 1 ? "Overdub: a MIDI take merges into the clip it lands on."
                               : mode == 2 ? "Replace: recording clears the span it covers, then fills it."
                                           : "New take: each MIDI take makes a new clip.",
                                 dontSendNotification);
        };
        transportBar.onCaptureMidi = [this] { captureRetrospective(); };
        transportBar.onMidiClockSettings = [this] { configureMidiClockSync(); };
        transportBar.onAudioRecordMode = [this] (int m) { audioRecordMode = juce::jlimit (0, 2, m); };
        transportBar.onTestToneToggled   = [this] (bool on) { tone.setEnabled (on); };
        transportBar.onOpenSettings = [this] { openSettings(); };
        // The same path as the window's close button: unsaved changes are offered first.
        transportBar.onQuit = []
        {
            if (auto* app = juce::JUCEApplicationBase::getInstance())
                app->systemRequestedQuit();
        };
        transportBar.onOpenAbout    = [this] { openAbout(); };
        transportBar.onShowShortcuts = [this] { openShortcuts(); };
        transportBar.onGuidedTour    = [this] { openGuidedTour(); };
        transportBar.onReportBug     = [this]
        {
            if (! feedback::bugReportUrl (systemInfoForReports()).launchInDefaultBrowser())
                statusLabel.setText ("Couldn't open a browser. The project's issues are at "
                                     + juce::String (feedback::repositoryUrl) + "/issues",
                                     juce::dontSendNotification);
        };
        transportBar.onSendFeedback  = [this]
        {
            if (! feedback::feedbackUrl().launchInDefaultBrowser())
                statusLabel.setText ("Couldn't open a browser. Feedback goes to "
                                     + feedback::feedbackUrl().toString (false),
                                     juce::dontSendNotification);
        };
        transportBar.onCopySystemInfo = [this]
        {
            juce::SystemClipboard::copyTextToClipboard (feedback::describe (systemInfoForReports()));
            statusLabel.setText ("System info copied: version, OS and audio settings, for a bug report.",
                                 juce::dontSendNotification);
        };
        transportBar.onToggleDockPanel = [this] (int index) { toggleDetachedDockPanel (index); };
        transportBar.onRedockAllDockPanels = [this] { redockAllDockPanels(); };
        transportBar.isDockPanelDetachedFn = [this] (int index) { return isDockPanelDetached (index); };
        transportBar.isDockPanelAvailableFn = [this] (int index)
        {
            return dockPanelIsAvailable (index);
        };
        // "New project" honours the default-template preference: with one
        // chosen, skip the chooser and go straight there. Still gated by the
        // unsaved-changes prompt, because a new project discards the old one.
        transportBar.onNewProject = [this]
        {
            const auto preset = settings.getDefaultTemplate();
            if (preset.isEmpty())
            {
                openWelcome();
                return;
            }
            Component::SafePointer<MainComponent> safe (this);
            confirmDiscardChanges (
                [safe, preset]
                {
                    if (safe == nullptr) return;
                    safe->startNewProjectFromTemplate (preset);
                },
                "Save your changes before starting a new project?");
        };

        // Edit menu — undo/redo mirror the keyboard shortcuts; the query lambdas
        // let the menu show the live enabled state + the next action's name.
        transportBar.onUndo      = [this] { model.undo.undo(); };
        transportBar.onRedo      = [this] { model.undo.redo(); };
        transportBar.canUndoFn   = [this] { return model.undo.canUndo(); };
        transportBar.canRedoFn   = [this] { return model.undo.canRedo(); };
        transportBar.undoNameFn  = [this] { return model.undo.getUndoDescription(); };
        transportBar.redoNameFn  = [this] { return model.undo.getRedoDescription(); };
        transportBar.onAddTrack  = mixer.onAddTrack;   // Track menu reuses the mixer's add-track path

        // The fader edits the MODEL (so gain is part of the document and
        // undo/save work); the model listener pushes it on to the engine.
        transportBar.onZoomOut = [this] { timeline.zoomOut(); };
        // Cmd+Shift+F frames the selection; see keyPressed.

        transportBar.onClearOverruns = [this]
        {
            engine.clearOverrunCount();
            engine.clearDiskDropoutCount();
        };
        transportBar.onCommandPalette = [this] { openCommandPalette(); };
        transportBar.onFullScreen     = [this] { toggleFullScreen(); };
        transportBar.onDistractionFree = [this] { toggleDistractionFree(); };
        transportBar.onOpenMidiMappings = [this] { openMidiMappings(); };
        transportBar.onOpenTuner       = [this]
        {
            markPassiveForAgents (showFloating ("Tuner", std::make_unique<TunerPanel> (engine)));
        };
        transportBar.onOpenScope       = [this]
        {
            markPassiveForAgents (showFloating ("Oscilloscope", std::make_unique<ScopePanel> (engine)));
        };

        transportBar.onZoomIn  = [this] { timeline.zoomIn(); };
        transportBar.onZoomFit = [this] { timeline.zoomToFit(); };

        const auto applyTransportTempo = [this] (double bpm)
        {
            const double q = model.secondsToBeats (engine.getPlayheadSeconds());
            auto active = model.tempoPoints().getChild (0);
            for (const auto point : model.tempoPoints())
                if ((double) point.getProperty (ids::time, 0.0) <= q + 1.0e-9)
                    active = point;
            model.setTempoPoint (active,
                                 (double) active.getProperty (ids::time, 0.0), bpm);
            // Defer the (expensive) pitch-preserving bake until the tempo stops
            // moving — until then rebuildEngineState rides the live repitch path.
            warpBakePending = true;
            lastTempoEditMs = juce::Time::getMillisecondCounter();
            if (abletonLink.isEnabled())
                abletonLink.requestTempo (bpm);
        };
        transportBar.onBpmChanged = [this, applyTransportTempo] (double bpm)
        {
            const auto now = juce::Time::getMillisecondCounter();
            if (lastTempoEditMs == 0 || now - lastTempoEditMs > 600)
                model.undo.beginNewTransaction ("Tempo");
            applyTransportTempo (bpm);
        };
        transportBar.onTapTempo = [this, applyTransportTempo] (double bpm, int taps)
        {
            if (taps == 2)
                model.undo.beginNewTransaction ("Tap tempo");
            applyTransportTempo (bpm);
            statusLabel.setText ("Tap tempo: " + String (bpm, 1) + " BPM ("
                                 + String (taps) + " taps)", dontSendNotification);
        };
        transportBar.setBpm (model.getBpm());
        transportBar.onTimeSigChanged = [this] (int n, int d)
        {
            model.undo.beginNewTransaction ("Time signature");
            const double q = model.secondsToBeats (engine.getPlayheadSeconds());
            auto active = model.timeSignaturePoints().getChild (0);
            for (const auto point : model.timeSignaturePoints())
                if ((double) point.getProperty (ids::time, 0.0) <= q + 1.0e-9)
                    active = point;
            model.setTimeSignaturePoint (
                active, (double) active.getProperty (ids::time, 0.0), n, d);
        };
        transportBar.onLoopToggled      = [this] (bool on) { timeline.setLoopEnabled (on); };
        transportBar.onMetronomeToggled = [this] (bool on) { engine.setMetronome (on); };
        transportBar.onMetronomeSubdivision = [this] (int subdivision)
        {
            settings.setMetronomeSubdivision (subdivision);
            updateMetronomeSettings();
        };
        transportBar.onMetronomeLevel = [this] (float levelDb)
        {
            settings.setMetronomeLevelDb (levelDb);
            updateMetronomeSettings();
        };
        transportBar.onMetronomeRoute = [this] (bool toCue)
        {
            settings.setMetronomeToCue (toCue);
            updateMetronomeSettings();
            statusLabel.setText (toCue
                ? "Metronome routed to cue (falls back to main if no cue pair is available)."
                : "Metronome routed to the main monitor output.", dontSendNotification);
        };
        updateMetronomeSettings();
        engine.setCountInBars (settings.getCountInBars());   // restore the saved pre-roll setting

        // Count-in button: bars>0 IS the armed state. Toggling on uses the saved
        // bar count (defaulting to 1 bar if none was set); off clears it.
        transportBar.onCountInToggled = [this] (bool on)
        {
            int bars = on ? juce::jmax (1, settings.getCountInBars()) : 0;
            settings.setCountInBars (bars);
            engine.setCountInBars (bars);
        };
        transportBar.setCountIn (settings.getCountInBars() > 0);   // reflect the restored state

        timeline.onSeek = [this] (double t)
        {
            engine.seekSeconds (t);
            const auto tempo = model.tempoMap();
            midiClockOutput.requestLocate (t, tempo.toQuarters (t));
        };
        timeline.onLoopChanged = [this] (bool on, double s, double e)
        {
            engine.setLoop (on, s, e);
            loopOnCache = on; loopStartCache = s; loopEndCache = e;
            editor.setLoopRegion (on, s, e);   // show it in the MIDI editor too
            // Auto-punch tracks the loop region (and only engages with one set).
            engine.setPunch (punchEnabled && on, s, e);
        };

        model.state.addListener (this);
        rebuildEngineState();
        refreshAbletonLink();

        // Agent access is opt-in and off by default; package smoke runs never
        // open the socket. The indicator only appears while agents may connect.
        agentBridge = std::make_unique<AgentBridge> (*this);
        applyAgentAccessSetting();

        // Undo steps for host edits to a plug-in's own state (DrumMachine pads)
        // reach the plug-in through this; it is emptied on destruction.
        pluginStateApplier = std::make_shared<PluginStateChange::Applier> (
            [this] (const juce::String& nodeId, const juce::MemoryBlock& state)
            {
                const auto found = instances.find (nodeId);
                if (found == instances.end() || found->second == nullptr || state.isEmpty())
                    return false;
                found->second->setStateInformation (state.getData(), (int) state.getSize());
                if (auto node = model.getPluginNodeById (nodeId); node.isValid())
                    model.setPluginStateBlob (node, state.toBase64Encoding());
                // The state watcher hands it to an isolated worker, if any.
                if (const auto watcher = pluginStateWatchers.find (nodeId);
                    watcher != pluginStateWatchers.end())
                    watcher->second->dirty.store (true, std::memory_order_release);
                setDirty (true);
                return true;
            });

        tone.setGainDb (-18.0f);


        // Establish usable bounds before the first visibility pass. Previously
        // the appear animation captured zero-sized targets, then overwrote the
        // real bounds after setSize(), leaving a restored sidebar absent until
        // another workspace switch forced a layout.
        setSize (1280, 720);
        updateShellVisibility (false); // exact restored state before the first usable frame
        sendLookAndFeelChange();    // sync any cached colours to the loaded theme

        setWantsKeyboardFocus (true);
        lastAutosaveMs = juce::Time::getMillisecondCounter();   // first autosave one interval from now
        startTimerHz (30);          // playhead/status refresh + engine GC + record drain
        // Boot splash on top of everything, created BEFORE the heavy init so it
        // paints first instead of the user seeing a frozen half-built window.
        // setSize() already ran (above) with the splash still null, so size it
        // explicitly here — otherwise it stays 0x0 and never shows.
        splash = std::make_unique<SplashScreen>();
        addAndMakeVisible (*splash);
        splash->setBounds (getLocalBounds());
        splash->toFront (false);
        splash->onFinished = [this]
        {
            if (splash == nullptr) return;
            juce::Desktop::getInstance().getAnimator().fadeOut (splash.get(), 350);
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (380,
                [safe]
                { if (safe != nullptr) safe->splash.reset(); });
        };
        splash->setStage (0.15f);

        // Defer the slow work (audio-device init + first-run plugin scan) so the
        // splash gets to paint at least one frame before the stall. SafePointer
        // guards against the window closing during the brief delay.
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (90, [safe] { if (safe != nullptr) safe->bootstrap(); });
    }

    // Runs on the message thread shortly after the window (and splash) are up.
    // Each milestone nudges the splash bar; the device-open and first-run scan
    // are the genuinely slow steps, so they happen here, behind the splash.
    void MainComponent::bootstrap()
    {
        if (splash != nullptr) splash->setStage (0.40f);

        // Package smoke must not depend on hardware daemons or start first-run
        // scans; dedicated tests cover audio and scan behavior. Window
        // construction and the message loop are still exercised.
        if (startupSmokeMode)
        {
            if (splash != nullptr)
                splash->finishBoot();
            return;
        }

        // Attach audioSourcePlayer cleanly without probing failing duplex
        // defaults, then open saved/default hardware with progressive fallback
        // down to (2, 2) and output-only (0, 2) for capture-less setups.
        setAudioChannels (0, 0, nullptr);
        const auto savedAudioXml = settings.getAudioDeviceState();
        const auto audioStartup = audio_startup::openStartupAudioDevice (
            deviceManager, savedAudioXml.get());
        startupAudioOutputOnly = audioStartup.opened && audioStartup.outputOnlyFallback;
        refreshMidiInputs();
        deviceManager.addChangeListener (this);   // persist device changes
        engine.setCueGainDb (settings.getCueGainDb());
        updateMonitorRouting();
        updateCueRouting();

        // Replace an empty persisted DEVICESETUP XML immediately once a real
        // working device opens so subsequent launches stay healthy.
        if (audioStartup.opened && audioStartup.discardedEmptySavedState)
            if (auto xml = deviceManager.createStateXml();
                audio_startup::hasUsableSavedAudioDevice (xml.get()))
                settings.setAudioDeviceState (std::move (xml));

        if (splash != nullptr) splash->setStage (0.65f);

        // Let the 0.65 frame paint, then run the (first-run only) plugin scan.
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (60, [safe]
        {
            if (safe == nullptr) return;
            if (safe->splash != nullptr) safe->splash->setStage (0.85f);

            // Finishing up: complete the splash + greet first-time users.
            auto finishUp = [safe]
            {
                if (safe == nullptr) return;
                if (safe->splash != nullptr) { safe->splash->setStatus ({}); safe->splash->finishBoot(); }
                safe->restoreDetachedDockPanels();
                if (! safe->settings.getHasSeenWelcome())
                {
                    safe->settings.setHasSeenWelcome (true);
                    safe->showStartCards();
                }
                else
                {
                    // A leftover untitled autosave means the last session
                    // crashed with unsaved edits — offer to bring them back.
                    safe->offerStartupRecovery();
                    safe->maybeOpenFirstRunTour();
                }

                // Defer any "No audio device" alert until after the splash
                // fades out so it never blocks or obscures the loading screen.
                if (safe->deviceManager.getCurrentAudioDevice() == nullptr
                    && ! safe->startupAudioWarningShown)
                {
                    safe->startupAudioWarningShown = true;
                    juce::Timer::callAfterDelay (900, [safe]
                    {
                        if (safe == nullptr || safe->deviceManager.getCurrentAudioDevice() != nullptr)
                            return;
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "No audio device",
                            "Couldn't open an audio device. Check Settings > Audio.");
                    });
                }
                else if (safe->startupAudioOutputOnly)
                {
                    safe->startupAudioOutputOnly = false;
                    safe->statusLabel.setText (
                        "Audio output ready (no microphone/input detected - check Settings > Audio to enable input).",
                        juce::dontSendNotification);
                }
            };

            // Already scanned (or a prior version populated the list)? Skip
            // it, unless this app's own plug-in folder has bundles the list
            // has never seen (an update that adds plug-ins, or a list scanned
            // before they were built): the scan below only probes new files.
            if ((safe->settings.getHasScannedPlugins()
                 || safe->pluginHost.getKnownPlugins().getNumTypes() > 0)
                && ! safe->pluginHost.hasUnlistedBundledPlugins())
            {
                safe->settings.setHasScannedPlugins (true);
                finishUp();
                return;
            }

            // First run: scan on a BACKGROUND thread so the splash keeps
            // animating, driving its bar/status from real progress.
            safe->statusLabel.setText ("Scanning plugins...", juce::dontSendNotification);
            safe->pluginHost.startBackgroundScan (
                [safe] (float p, juce::String status)
                {
                    if (safe == nullptr || safe->splash == nullptr) return;
                    safe->splash->setStage (0.85f + 0.10f * juce::jlimit (0.0f, 1.0f, p));
                    safe->splash->setStatus (status.isNotEmpty() ? status
                                                                 : juce::String ("scanning plugins"));
                },
                [safe, finishUp]
                {
                    if (safe == nullptr) return;
                    const int n = safe->pluginHost.getKnownPlugins().getNumTypes();
                    safe->statusLabel.setText ("Found " + juce::String (n)
                                               + " plugin(s). Add them from a track's FX button.",
                                               juce::dontSendNotification);
                    finishUp();
                });
        });
    }

    MainComponent::~MainComponent()
    {
        // Close agent connections before anything they could reach is torn down.
        agentBridge.reset();
        *pluginStateApplier = nullptr;   // undo steps that outlive us become no-ops

        // These windows host non-owned member panels. Destroy their wrappers
        // before the panels themselves begin member destruction.
        for (auto& window : detachedDockWindows)
            window.reset();

        // Clean exit (saved or deliberately discarded): the sidecar's job is
        // done. A crash never reaches this line — the sidecar survives for the
        // recovery offer on the next launch.
        if (autosaveWritten != File())
            autosaveWritten.deleteFile();

        midiClockOutput.updateTransport (false, false, 0.0, 0.0, model.getBpm());
        abletonLink.setMode (AbletonLinkSync::Mode::off, model.getBpm());
        deviceManager.removeChangeListener (this);
        deviceManager.removeMidiInputDeviceCallback ({}, this);
        keyboardState.removeListener (this);
        model.state.removeListener (this);
        shutdownAudio();            // stops the callback before members die
        engine.setExternalMidiSink (nullptr);
        pluginStateWatchers.clear(); // detach processor listeners before instances die
        pluginParamWatchers.clear(); // detach parameter listeners before instances die
    }

    void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
    {
        // The device selection changed (interface / rate / buffer) — remember it
        // so the next launch restores it instead of falling back to defaults.
        if (source == &deviceManager)
        {
            if (audio_startup::shouldPersistAudioDeviceState (deviceManager))
                if (auto xml = deviceManager.createStateXml();
                    audio_startup::hasUsableSavedAudioDevice (xml.get()))
                    settings.setAudioDeviceState (std::move (xml));
            updateMonitorRouting();
            updateCueRouting();
            rebuildEngineState();
            if (auto* device = deviceManager.getCurrentAudioDevice())
                abletonLink.setOutputLatencySamples (device->getOutputLatencyInSamples());

            // Device vanished mid-session (interface unplugged): warn — the
            // user may believe they're still monitoring/recording.
            if (deviceManager.getCurrentAudioDevice() == nullptr)
                statusLabel.setText ("Warning: audio device lost - check Settings > Audio.",
                                     dontSendNotification);
        }
    }

    // ── MIDI input ──────────────────────────────────────────────────────────────
    // MidiKeyboardState hands us the channel the note arrived on; keeping it
    // (rather than rewriting everything to channel 1) is what lets a
    // multi-timbral or MPE controller record as the part it actually played.
    void MainComponent::pushMidiRecordEvent (const juce::MidiMessage& message)
    {
        // A producer can pass the first check just as the message thread stops
        // recording. Count in-flight writers and check again so stop can wait
        // for the final accepted event before draining the FIFO.
        if (! midiRecording.load (std::memory_order_acquire)
            || ! engine.isRecordCaptureActive())
            return;

        midiRecordWriters.fetch_add (1, std::memory_order_acq_rel);
        if (! midiRecording.load (std::memory_order_acquire)
            || ! engine.isRecordCaptureActive())
        {
            midiRecordWriters.fetch_sub (1, std::memory_order_release);
            return;
        }

        // AbstractFifo is single-producer. Hardware input and the on-screen
        // keyboard may arrive on different threads, so serialize the very
        // short reservation/copy/commit operation.
        const juce::SpinLock::ScopedLockType writerLock (midiRecordWriterLock);
        int s1, n1, s2, n2;
        midiRecFifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 > 0)
        {
            midiRecRing[(size_t) s1] = { engine.getPlayheadSeconds(), message,
                                         engine.getRecordCapturedSamples() };
            midiRecFifo.finishedWrite (1);
        }
        else
        {
            midiRecordOverflowed.store (true, std::memory_order_relaxed);
        }

        midiRecordWriters.fetch_sub (1, std::memory_order_release);
    }

    void MainComponent::handleNoteOn (juce::MidiKeyboardState*, int midiChannel,
                                      int note, float velocity)
    {
        const int ch = juce::jlimit (1, 16, midiChannel);
        // May run on the MIDI thread (controllers) — lock-free pushes only.
        engine.pushLiveEvent (note, velocity, true, ch);
        pushRetroEvent (juce::MidiMessage::noteOn (ch, note, velocity));
        pushMidiRecordEvent (juce::MidiMessage::noteOn (ch, note, velocity));
    }

    void MainComponent::handleNoteOff (juce::MidiKeyboardState*, int midiChannel, int note, float)
    {
        const int ch = juce::jlimit (1, 16, midiChannel);
        engine.pushLiveEvent (note, 0.0f, false, ch);
        pushRetroEvent (juce::MidiMessage::noteOff (ch, note));
        pushMidiRecordEvent (juce::MidiMessage::noteOff (ch, note));
    }

    void MainComponent::handleIncomingMidiMessage (juce::MidiInput* source,
                                                    const juce::MidiMessage& m)
    {
        const auto sourceHash = source != nullptr ? source->getIdentifier().hashCode64() : 0;
        const auto surfaceProtocol = control_surface::protocolFromInt (
            controlSurfaceProtocol.load (std::memory_order_relaxed));
        if (surfaceProtocol != control_surface::Protocol::off
            && sourceHash != 0
            && sourceHash == controlSurfaceInputHash.load (std::memory_order_relaxed))
        {
            control_surface::Event event;
            if (controlSurfaceDecoder.decode (surfaceProtocol, m, event)
                && event.type != control_surface::EventType::none)
            {
                int s1, n1, s2, n2;
                controlSurfaceFifo.prepareToWrite (1, s1, n1, s2, n2);
                if (n1 > 0)
                {
                    controlSurfaceEvents[(size_t) s1] = event;
                    controlSurfaceFifo.finishedWrite (1);
                }
                else
                    controlSurfaceOverflowed.store (true, std::memory_order_relaxed);
            }
            return; // a dedicated surface port never leaks into musical MIDI
        }

        int locateHours = 0, locateMinutes = 0, locateSeconds = 0, locateFrames = 0;
        const bool isMmcLocate = m.isMidiMachineControlGoto (
            locateHours, locateMinutes, locateSeconds, locateFrames);
        const bool isMmcCommand = m.isMidiMachineControlMessage();
        const bool isMtcQuarterFrame = m.isQuarterFrame();
        const bool isMtcFullFrame = m.isFullFrame();
        int mtcHours = 0, mtcMinutes = 0, mtcSeconds = 0, mtcFrames = 0;
        juce::MidiMessage::SmpteTimecodeType mtcRate = juce::MidiMessage::fps30;
        if (isMtcFullFrame)
            m.getFullFrameParameters (mtcHours, mtcMinutes, mtcSeconds, mtcFrames, mtcRate);
        const bool isSyncMessage = m.isMidiClock() || m.isMidiStart() || m.isMidiContinue()
                                || m.isMidiStop() || m.isSongPositionPointer()
                                || isMmcCommand || isMmcLocate
                                || isMtcQuarterFrame || isMtcFullFrame;
        if (isSyncMessage)
        {
            const auto selectedHash = midiClockInputDeviceHash.load (std::memory_order_relaxed);
            if (source != nullptr && selectedHash != 0
                && sourceHash == selectedHash)
            {
                MidiSyncEvent event;
                event.timestampMs = Time::getMillisecondCounterHiRes();
                event.deviceHash = sourceHash;
                if (m.isMidiClock())                  event.type = MidiSyncEventType::clock;
                else if (m.isMidiStart())            event.type = MidiSyncEventType::start;
                else if (m.isMidiContinue())         event.type = MidiSyncEventType::continuePlaying;
                else if (m.isMidiStop())             event.type = MidiSyncEventType::stop;
                else if (m.isSongPositionPointer())
                {
                    event.type = MidiSyncEventType::songPosition;
                    event.value = m.getSongPositionPointerMidiBeat();
                }
                else if (isMmcLocate)
                {
                    event.type = MidiSyncEventType::mmcLocate;
                    event.value = ((locateHours & 0xff) << 24)
                                | ((locateMinutes & 0xff) << 16)
                                | ((locateSeconds & 0xff) << 8)
                                | (locateFrames & 0xff);
                }
                else if (isMtcQuarterFrame)
                {
                    event.type = MidiSyncEventType::mtcQuarterFrame;
                    event.value = m.getQuarterFrameSequenceNumber();
                    event.aux = m.getQuarterFrameValue();
                }
                else if (isMtcFullFrame)
                {
                    event.type = MidiSyncEventType::mtcFullFrame;
                    event.value = ((mtcHours & 0xff) << 24)
                                | ((mtcMinutes & 0xff) << 16)
                                | ((mtcSeconds & 0xff) << 8)
                                | (mtcFrames & 0xff);
                    event.aux = (int) mtcRate;
                }
                else
                {
                    switch (m.getMidiMachineControlCommand())
                    {
                        case juce::MidiMessage::mmc_play:
                        case juce::MidiMessage::mmc_deferredplay:
                            event.type = MidiSyncEventType::mmcPlay; break;
                        case juce::MidiMessage::mmc_stop:
                            event.type = MidiSyncEventType::mmcStop; break;
                        case juce::MidiMessage::mmc_pause:
                            event.type = MidiSyncEventType::mmcPause; break;
                        case juce::MidiMessage::mmc_recordStart:
                            event.type = MidiSyncEventType::mmcRecordStart; break;
                        case juce::MidiMessage::mmc_recordStop:
                            event.type = MidiSyncEventType::mmcRecordStop; break;
                        case juce::MidiMessage::mmc_fastforward:
                            event.type = MidiSyncEventType::mmcFastForward; break;
                        case juce::MidiMessage::mmc_rewind:
                            event.type = MidiSyncEventType::mmcRewind; break;
                    }
                }

                int s1, n1, s2, n2;
                midiSyncFifo.prepareToWrite (1, s1, n1, s2, n2);
                if (n1 > 0)
                {
                    midiSyncEvents[(size_t) s1] = event;
                    midiSyncFifo.finishedWrite (1);
                }
                else
                    midiSyncOverflowed.store (true, std::memory_order_relaxed);

                // These methods only publish atomics. Acting here removes the
                // 0..33 ms UI-timer delay from Start/Stop; the FIFO still does
                // model/SPP/recording work on the message thread.
                if (m.isMidiStart())
                {
                    engine.seekSeconds (0.0);
                    engine.play();
                }
                else if (m.isMidiContinue())
                    engine.play();
                else if (m.isMidiStop())
                    engine.stop();
                else if (isMmcCommand)
                {
                    const auto command = m.getMidiMachineControlCommand();
                    if (command == juce::MidiMessage::mmc_play
                        || command == juce::MidiMessage::mmc_deferredplay)
                        engine.play();
                    else if (command == juce::MidiMessage::mmc_stop
                             || command == juce::MidiMessage::mmc_pause)
                        engine.stop();
                    else if (command == juce::MidiMessage::mmc_fastforward
                             || command == juce::MidiMessage::mmc_rewind)
                        engine.stop();
                }
            }
            return; // realtime/system-common messages are not performance data
        }

        // Notes still route through MidiKeyboardState below, but a copy of their
        // gate is made available to MIDI Learn so note-emitting pedals and pad
        // buttons can trigger commands without sacrificing musical routing.
        if (m.isController() || m.isPitchWheel() || m.isChannelPressure()
            || m.isAftertouch() || m.isNoteOnOrOff())
        {
            MidiControlEvent event;
            event.channel = (uint8_t) juce::jlimit (1, 16, m.getChannel());
            event.deviceHash = sourceHash;
            if (m.isController())
            {
                event.kind = 0;
                event.number = (uint8_t) juce::jlimit (0, 127, m.getControllerNumber());
                event.value = (float) m.getControllerValue() / 127.0f;
            }
            else if (m.isPitchWheel())
            {
                event.kind = 1;
                event.value = (float) m.getPitchWheelValue() / 16383.0f;
            }
            else if (m.isChannelPressure())
            {
                event.kind = 2;
                event.value = (float) m.getChannelPressureValue() / 127.0f;
            }
            else if (m.isAftertouch())
            {
                event.kind = 3;
                event.number = (uint8_t) juce::jlimit (0, 127, m.getNoteNumber());
                event.value = (float) m.getAfterTouchValue() / 127.0f;
            }
            else
            {
                event.kind = 4;
                event.number = (uint8_t) juce::jlimit (0, 127, m.getNoteNumber());
                event.value = m.isNoteOn() ? 1.0f : 0.0f;
            }

            int s1, n1, s2, n2;
            midiControlFifo.prepareToWrite (1, s1, n1, s2, n2);
            if (n1 > 0)
            {
                midiControlEvents[(size_t) s1] = event;
                midiControlFifo.finishedWrite (1);
            }
            else
                midiControlOverflowed.store (true, std::memory_order_relaxed);
        }

        keyboardState.processNextMidiEvent (m);

        if (m.isController() || m.isPitchWheel() || m.isChannelPressure() || m.isAftertouch())
            engine.pushLiveMessage (m);

        if (m.isController() || m.isPitchWheel() || m.isChannelPressure() || m.isAftertouch())
            pushMidiRecordEvent (m);
    }

    void MainComponent::requestMidiLearn (const juce::String& type,
                                          const juce::String& targetId,
                                          int parameter)
    {
        if ((type != "macro" && type != "plugin" && type != "command")
            || targetId.isEmpty())
            return;
        // Discard motion queued before the click. Only a controller moved
        // after Learn was armed is eligible to become the assignment.
        int s1, n1, s2, n2;
        midiControlFifo.prepareToRead (midiControlFifo.getNumReady(), s1, n1, s2, n2);
        midiControlFifo.finishedRead (n1 + n2);
        midiLearnTargetType = type;
        midiLearnTargetId = targetId;
        midiLearnTargetParam = parameter;
        midiLearnArmed.store (true, std::memory_order_release);
        statusLabel.setText ("MIDI Learn armed - move a controller now.",
                             juce::dontSendNotification);
    }

    void MainComponent::drainMidiControlMappings()
    {
        if (midiControlOverflowed.exchange (false, std::memory_order_acq_rel))
            statusLabel.setText ("Warning: MIDI control overload - some controller moves were dropped.",
                                 juce::dontSendNotification);

        using SourceKey = std::tuple<juce::String, int, juce::int64>;
        std::map<SourceKey, float> latest;
        std::vector<std::pair<SourceKey, float>> ordered;
        bool haveFirst = false;
        juce::String firstRef;
        int firstChannel = 1;
        juce::int64 firstDeviceHash = 0;
        int s1, n1, s2, n2;
        midiControlFifo.prepareToRead (midiControlFifo.getNumReady(), s1, n1, s2, n2);
        auto consume = [&] (const MidiControlEvent& event)
        {
            juce::String ref;
            if (event.kind == 0)      ref = "cc" + juce::String ((int) event.number);
            else if (event.kind == 1) ref = "pitchbend";
            else if (event.kind == 2) ref = "chanpress";
            else if (event.kind == 3) ref = "keypress" + juce::String ((int) event.number);
            else                      ref = "note" + juce::String ((int) event.number);
            if (! haveFirst)
            {
                haveFirst = true;
                firstRef = ref;
                firstChannel = (int) event.channel;
                firstDeviceHash = event.deviceHash;
            }
            SourceKey key { ref, (int) event.channel, event.deviceHash };
            latest[key] = event.value;
            ordered.emplace_back (std::move (key), event.value);
        };
        for (int i = 0; i < n1; ++i) consume (midiControlEvents[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) consume (midiControlEvents[(size_t) (s2 + i)]);
        midiControlFifo.finishedRead (n1 + n2);
        if (latest.empty()) return;

        if (midiLearnArmed.exchange (false, std::memory_order_acq_rel))
        {
            juce::String sourceDevice;
            for (const auto& device : juce::MidiInput::getAvailableDevices())
                if (device.identifier.hashCode64() == firstDeviceHash)
                    sourceDevice = device.identifier;
            model.undo.beginNewTransaction ("MIDI learn");
            model.addMidiMapping (firstRef, firstChannel,
                                  midiLearnTargetType, midiLearnTargetId,
                                  midiLearnTargetParam, sourceDevice);
            statusLabel.setText ("MIDI Learn: " + firstRef
                                    + " channel " + juce::String (firstChannel)
                                    + " mapped successfully.",
                                 juce::dontSendNotification);
        }

        auto findMacro = [this] (const juce::String& id)
        {
            for (const auto track : model.tracks())
                for (const auto mod : ProjectModel::getModulators (track))
                    if (mod[ids::id].toString() == id)
                        return mod;
            return juce::ValueTree();
        };

        for (const auto& [source, input] : latest)
            for (const auto mapping : model.midiMappings())
            {
                if (! mapping.hasType (ids::MidiMapping)
                    || mapping[ids::controllerRef].toString() != std::get<0> (source))
                    continue;
                const int wantedChannel = (int) mapping.getProperty (ids::channel, 0);
                if (wantedChannel != 0 && wantedChannel != std::get<1> (source))
                    continue;
                const auto wantedDevice = mapping[ids::sourceDevice].toString();
                if (wantedDevice.isNotEmpty()
                    && wantedDevice.hashCode64() != std::get<2> (source))
                    continue;
                const float value = ProjectModel::applyMidiMapping (mapping, input);
                const auto type = mapping[ids::targetType].toString();
                const auto targetId = mapping[ids::targetId].toString();
                if (type == "macro")
                {
                    if (auto macro = findMacro (targetId); macro.isValid())
                        model.setModMacroValueFromController (macro, value);
                }
                else if (type == "plugin")
                {
                    const int parameter = (int) mapping.getProperty (ids::targetParam, -1);
                    auto instance = instances.find (targetId);
                    if (instance == instances.end()) continue;
                    const auto& parameters = instance->second->getParameters();
                    if (parameter >= 0 && parameter < parameters.size()
                        && parameters[parameter] != nullptr)
                        parameters[parameter]->setValueNotifyingHost (value);
                }
                // Command mappings are processed in FIFO order below. Unlike
                // continuous controls, a fast press+release must not be folded
                // into only its last value during one UI timer interval.
            }

        for (const auto& [source, input] : ordered)
            for (const auto mapping : model.midiMappings())
            {
                if (! mapping.hasType (ids::MidiMapping)
                    || mapping[ids::targetType].toString() != "command"
                    || mapping[ids::controllerRef].toString() != std::get<0> (source))
                    continue;
                const int wantedChannel = (int) mapping.getProperty (ids::channel, 0);
                if (wantedChannel != 0 && wantedChannel != std::get<1> (source))
                    continue;
                const auto wantedDevice = mapping[ids::sourceDevice].toString();
                if (wantedDevice.isNotEmpty()
                    && wantedDevice.hashCode64() != std::get<2> (source))
                    continue;

                const bool pressed = ProjectModel::applyMidiMapping (mapping, input) >= 0.5f;
                const auto mappingId = mapping[ids::id].toString();
                const bool wasPressed = midiCommandPressed[mappingId];
                midiCommandPressed[mappingId] = pressed;
                if (pressed && ! wasPressed)
                    executeControlCommand (control_surface::commandFromId (
                        mapping[ids::targetId].toString()));
            }
    }

    void MainComponent::refreshMidiInputs()
    {
        // Enabling is idempotent, so re-running on a device-list change simply
        // picks up anything newly connected; removed devices disable themselves.
        for (const auto& device : juce::MidiInput::getAvailableDevices())
            if (! deviceManager.isMidiInputDeviceEnabled (device.identifier))
                deviceManager.setMidiInputDeviceEnabled (device.identifier, true);
    }

    void MainComponent::refreshControlSurface()
    {
        const auto protocol = control_surface::protocolFromInt (
            settings.getControlSurfaceProtocol());
        const auto inputId = settings.getControlSurfaceInputIdentifier();
        const auto outputId = settings.getControlSurfaceOutputIdentifier();

        juce::int64 inputHash = 0;
        for (const auto& device : juce::MidiInput::getAvailableDevices())
            if (device.identifier == inputId)
                inputHash = device.identifier.hashCode64();

        controlSurfaceInputHash.store (inputHash, std::memory_order_release);
        controlSurfaceProtocol.store ((int) protocol, std::memory_order_release);
        controlSurfaceOutput.reset();
        if (protocol != control_surface::Protocol::off && outputId.isNotEmpty())
            for (const auto& device : juce::MidiOutput::getAvailableDevices())
                if (device.identifier == outputId)
                {
                    controlSurfaceOutput = juce::MidiOutput::openDevice (device.identifier);
                    break;
                }

        controlSurfaceBank = juce::jlimit (
            0, juce::jmax (0, model.tracks().getNumChildren() - 1), controlSurfaceBank);
        controlSurfaceFaderFeedback.fill (-1);
        controlSurfacePanFeedback.fill (-1);
        controlSurfaceButtonFeedback.fill (-1);
        controlSurfaceMasterFaderFeedback = -1;
        controlSurfaceTransportFeedback = -1;
        lastControlSurfacePingMs = -1000.0;
        sendControlSurfaceFeedback (true);
    }

    void MainComponent::configureControlSurface()
    {
        const auto inputs = juce::MidiInput::getAvailableDevices();
        const auto outputs = juce::MidiOutput::getAvailableDevices();
        juce::StringArray inputNames { "None" }, inputIds { juce::String() };
        juce::StringArray outputNames { "None" }, outputIds { juce::String() };
        int selectedInput = 1, selectedOutput = 1;
        const auto savedInput = settings.getControlSurfaceInputIdentifier();
        const auto savedOutput = settings.getControlSurfaceOutputIdentifier();

        for (const auto& device : inputs)
        {
            inputNames.add (device.name);
            inputIds.add (device.identifier);
            if (device.identifier == savedInput) selectedInput = inputNames.size();
        }
        if (savedInput.isNotEmpty() && selectedInput == 1)
        {
            inputNames.add ("Unavailable saved input");
            inputIds.add (savedInput);
            selectedInput = inputNames.size();
        }
        for (const auto& device : outputs)
        {
            outputNames.add (device.name);
            outputIds.add (device.identifier);
            if (device.identifier == savedOutput) selectedOutput = outputNames.size();
        }
        if (savedOutput.isNotEmpty() && selectedOutput == 1)
        {
            outputNames.add ("Unavailable saved output");
            outputIds.add (savedOutput);
            selectedOutput = outputNames.size();
        }

        auto* window = new AlertWindow (
            "Control surface",
            "Choose the dedicated MIDI ports exposed by the surface. Dish Soap consumes that input "
            "before musical MIDI routing, provides eight-track banking, and sends fader, pan, button "
            "and transport feedback when an output is selected.",
            MessageBoxIconType::InfoIcon);
        window->addComboBox ("protocol", { "Off", "Mackie Control (MCU)", "HUI" }, "Protocol");
        window->getComboBoxComponent ("protocol")->setSelectedId (
            settings.getControlSurfaceProtocol() + 1, dontSendNotification);
        window->addComboBox ("input", inputNames, "Input port");
        window->getComboBoxComponent ("input")->setSelectedId (selectedInput, dontSendNotification);
        window->addComboBox ("output", outputNames, "Output / feedback port");
        window->getComboBoxComponent ("output")->setSelectedId (selectedOutput, dontSendNotification);
        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));

        auto safe = Component::SafePointer<MainComponent> (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window, inputIds, outputIds] (int result)
            {
                const int protocol = window->getComboBoxComponent ("protocol")->getSelectedId() - 1;
                const int input = window->getComboBoxComponent ("input")->getSelectedId() - 1;
                const int output = window->getComboBoxComponent ("output")->getSelectedId() - 1;
                delete window;
                if (safe == nullptr || result == 0)
                    return;
                safe->settings.setControlSurfaceProtocol (protocol);
                safe->settings.setControlSurfaceInputIdentifier (
                    input >= 0 && input < inputIds.size() ? inputIds[input] : juce::String());
                safe->settings.setControlSurfaceOutputIdentifier (
                    output >= 0 && output < outputIds.size() ? outputIds[output] : juce::String());
                safe->refreshControlSurface();
                safe->statusLabel.setText (
                    protocol == 0 ? "Control surface disabled."
                                  : "Control surface configured; waiting for its MIDI input.",
                    dontSendNotification);
            }), true);
    }

    void MainComponent::executeControlCommand (control_surface::Command command)
    {
        using Command = control_surface::Command;
        switch (command)
        {
            case Command::play:     if (transportBar.onPlay) transportBar.onPlay(); break;
            case Command::stop:     if (transportBar.onStop) transportBar.onStop(); break;
            case Command::playStop:
                if (engine.isPlaying()) { if (transportBar.onStop) transportBar.onStop(); }
                else                    { if (transportBar.onPlay) transportBar.onPlay(); }
                break;
            case Command::record:    toggleRecord(); break;
            case Command::loop:      timeline.setLoopEnabled (! timeline.isLooping()); break;
            case Command::punch:
                punchEnabled = ! punchEnabled;
                transportBar.setPunch (punchEnabled);
                if (transportBar.onPunchToggled) transportBar.onPunchToggled (punchEnabled);
                break;
            case Command::rewind:        engine.seekSeconds (juce::jmax (0.0, engine.getPlayheadSeconds() - 1.0)); break;
            case Command::fastForward:   engine.seekSeconds (engine.getPlayheadSeconds() + 1.0); break;
            case Command::previousMarker: if (transportBar.onSkipBack) transportBar.onSkipBack(); break;
            case Command::nextMarker:     if (transportBar.onSkipForward) transportBar.onSkipForward(); break;
            case Command::addMarker:      timeline.addMarkerAtPlayhead(); break;
            case Command::tapTempo:       transportBar.tapTempo(); break;
            case Command::captureMidi:    captureRetrospective(); break;
            case Command::backToArrangement: engine.stopAllLauncher(); break;
            case Command::panic:          panic(); break;
            case Command::undo:           model.undo.undo(); break;
            case Command::redo:           model.undo.redo(); break;
            case Command::none:            break;
        }
    }

    void MainComponent::drainControlSurfaceEvents()
    {
        if (controlSurfaceOverflowed.exchange (false, std::memory_order_acq_rel))
            statusLabel.setText ("Control-surface overload - some moves were dropped.",
                                 dontSendNotification);

        int s1, n1, s2, n2;
        controlSurfaceFifo.prepareToRead (controlSurfaceFifo.getNumReady(), s1, n1, s2, n2);
        auto consume = [this] (const control_surface::Event& event)
        {
            using EventType = control_surface::EventType;
            if (event.type == EventType::bankDelta)
            {
                if (! event.pressed) return;
                const int lastBank = juce::jmax (0, model.tracks().getNumChildren() - 1);
                controlSurfaceBank = juce::jlimit (0, lastBank,
                                                   controlSurfaceBank + event.delta);
                sendControlSurfaceFeedback (true);
                statusLabel.setText ("Control-surface bank: track "
                    + String (controlSurfaceBank + 1), dontSendNotification);
                return;
            }

            if (event.type == EventType::command)
            {
                if (event.command == control_surface::Command::rewind
                    || event.command == control_surface::Command::fastForward)
                {
                    const int direction = event.command == control_surface::Command::rewind ? -1 : 1;
                    if (event.pressed)
                    {
                        controlSurfaceShuttleDirection = direction;
                        controlSurfaceShuttleTimestampMs = Time::getMillisecondCounterHiRes();
                    }
                    else if (controlSurfaceShuttleDirection == direction)
                        controlSurfaceShuttleDirection = 0;
                }
                else if (event.pressed)
                    executeControlCommand (event.command);
                return;
            }

            if (event.strip < 0 && event.type == EventType::trackFader)
            {
                const double now = Time::getMillisecondCounterHiRes();
                if (now - lastControlSurfaceEditMs > 500.0)
                    model.undo.beginNewTransaction ("Control surface master fader");
                lastControlSurfaceEditMs = now;
                model.setMasterGainDb (control_surface::gainDbFromFader (event.value));
                return;
            }

            const int trackIndex = controlSurfaceBank + event.strip;
            auto track = model.tracks().getChild (trackIndex);
            if (! track.isValid()) return;
            if (event.type == EventType::trackSelect)
            {
                if (event.pressed)
                    timeline.selectAdjacentTrack (trackIndex - timeline.getSelectedTrackIndex());
                return;
            }
            if ((event.type == EventType::trackArm || event.type == EventType::trackSolo
                 || event.type == EventType::trackMute) && ! event.pressed)
                return;

            if (event.type == EventType::trackArm)
            {
                model.undo.beginNewTransaction ("Control surface arm");
                model.setTrackArmed (track, ! ProjectModel::getTrackArmed (track));
            }
            else if (event.type == EventType::trackSolo)
            {
                model.undo.beginNewTransaction ("Control surface solo");
                model.setTrackSolo (track, ! ProjectModel::getTrackSolo (track));
            }
            else if (event.type == EventType::trackMute)
            {
                model.undo.beginNewTransaction ("Control surface mute");
                model.setTrackMute (track, ! ProjectModel::getTrackMute (track));
            }
            else if (event.type == EventType::trackFader
                     || event.type == EventType::trackPanDelta)
            {
                const double now = Time::getMillisecondCounterHiRes();
                if (now - lastControlSurfaceEditMs > 500.0)
                    model.undo.beginNewTransaction (event.type == EventType::trackFader
                        ? "Control surface fader" : "Control surface pan");
                lastControlSurfaceEditMs = now;
                if (event.type == EventType::trackFader)
                    model.setTrackGainDb (track, control_surface::gainDbFromFader (event.value));
                else
                    model.setTrackPan (track, ProjectModel::getTrackPan (track)
                                                + (float) event.delta * 0.02f);
            }
        };
        for (int i = 0; i < n1; ++i) consume (controlSurfaceEvents[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) consume (controlSurfaceEvents[(size_t) (s2 + i)]);
        controlSurfaceFifo.finishedRead (n1 + n2);

        if (controlSurfaceShuttleDirection != 0)
        {
            const double now = Time::getMillisecondCounterHiRes();
            const double elapsed = juce::jlimit (0.0, 0.1,
                (now - controlSurfaceShuttleTimestampMs) * 0.001);
            engine.seekSeconds (juce::jmax (0.0, engine.getPlayheadSeconds()
                + controlSurfaceShuttleDirection * 4.0 * elapsed));
            controlSurfaceShuttleTimestampMs = now;
        }
    }

    void MainComponent::sendControlSurfaceFeedback (bool force)
    {
        if (controlSurfaceOutput == nullptr)
            return;
        const auto protocol = control_surface::protocolFromInt (
            controlSurfaceProtocol.load (std::memory_order_relaxed));
        auto send = [this] (const MidiMessage& message)
        {
            if (controlSurfaceOutput != nullptr)
                controlSurfaceOutput->sendMessageNow (message);
        };
        auto sendHuiSwitch = [&send] (int zone, int port, bool on)
        {
            send (MidiMessage::controllerEvent (1, 12, zone));
            send (MidiMessage::controllerEvent (1, 44, (on ? 0x40 : 0) | port));
        };

        const double now = Time::getMillisecondCounterHiRes();
        if (protocol == control_surface::Protocol::hui
            && (force || now - lastControlSurfacePingMs >= 900.0))
        {
            // HUI surfaces use this host ping to keep their faders online.
            send (MidiMessage::noteOn (1, 0, (uint8) 0));
            lastControlSurfacePingMs = now;
        }

        for (int strip = 0; strip < 8; ++strip)
        {
            const int trackIndex = controlSurfaceBank + strip;
            const auto track = model.tracks().getChild (trackIndex);
            const int fader = track.isValid() ? juce::roundToInt (
                control_surface::faderFromGainDb (ProjectModel::getTrackGainDb (track)) * 16383.0f) : 0;
            const int pan = track.isValid() ? juce::jlimit (1, 11, juce::roundToInt (
                (ProjectModel::getTrackPan (track) + 1.0f) * 5.0f) + 1) : 6;
            const int buttons = track.isValid()
                ? (ProjectModel::getTrackArmed (track) ? 1 : 0)
                | (ProjectModel::getTrackSolo (track) ? 2 : 0)
                | (ProjectModel::getTrackMute (track) ? 4 : 0)
                | (timeline.getSelectedTrackIndex() == trackIndex ? 8 : 0) : 0;

            if (force || controlSurfaceFaderFeedback[(size_t) strip] != fader)
            {
                controlSurfaceFaderFeedback[(size_t) strip] = fader;
                if (protocol == control_surface::Protocol::mackieControl)
                    send (MidiMessage::pitchWheel (strip + 1, fader));
                else if (protocol == control_surface::Protocol::hui)
                {
                    send (MidiMessage::controllerEvent (1, strip, (fader >> 7) & 0x7f));
                    send (MidiMessage::controllerEvent (1, 32 + strip, fader & 0x7f));
                }
            }
            if (force || controlSurfacePanFeedback[(size_t) strip] != pan)
            {
                controlSurfacePanFeedback[(size_t) strip] = pan;
                if (protocol == control_surface::Protocol::mackieControl)
                    send (MidiMessage::controllerEvent (1, 48 + strip, 0x10 | pan));
                else if (protocol == control_surface::Protocol::hui)
                    send (MidiMessage::controllerEvent (1, 16 + strip, pan - 1));
            }
            if (force || controlSurfaceButtonFeedback[(size_t) strip] != buttons)
            {
                controlSurfaceButtonFeedback[(size_t) strip] = buttons;
                for (int bit = 0; bit < 4; ++bit)
                {
                    const bool on = (buttons & (1 << bit)) != 0;
                    if (protocol == control_surface::Protocol::mackieControl)
                        send (MidiMessage::noteOn (1, strip + bit * 8, (uint8) (on ? 127 : 0)));
                    else if (protocol == control_surface::Protocol::hui)
                    {
                        static constexpr int huiPorts[] { 7, 3, 2, 1 };
                        sendHuiSwitch (strip, huiPorts[bit], on);
                    }
                }
            }
        }

        const int masterFader = juce::roundToInt (
            control_surface::faderFromGainDb (model.getMasterGainDb()) * 16383.0f);
        if ((force || controlSurfaceMasterFaderFeedback != masterFader)
            && protocol == control_surface::Protocol::mackieControl)
        {
            controlSurfaceMasterFaderFeedback = masterFader;
            send (MidiMessage::pitchWheel (9, masterFader));
        }

        const int transport = (engine.isPlaying() ? 1 : 0)
                            | (engine.isRecording() ? 2 : 0)
                            | (timeline.isLooping() ? 4 : 0);
        if (force || transport != controlSurfaceTransportFeedback)
        {
            controlSurfaceTransportFeedback = transport;
            const bool playing = (transport & 1) != 0;
            const bool recording = (transport & 2) != 0;
            const bool looping = (transport & 4) != 0;
            if (protocol == control_surface::Protocol::mackieControl)
            {
                send (MidiMessage::noteOn (1, 93, (uint8) (playing ? 0 : 127)));
                send (MidiMessage::noteOn (1, 94, (uint8) (playing ? 127 : 0)));
                send (MidiMessage::noteOn (1, 95, (uint8) (recording ? 127 : 0)));
                send (MidiMessage::noteOn (1, 86, (uint8) (looping ? 127 : 0)));
            }
            else if (protocol == control_surface::Protocol::hui)
            {
                sendHuiSwitch (0x0e, 3, ! playing);
                sendHuiSwitch (0x0e, 4, playing);
                sendHuiSwitch (0x0e, 5, recording);
                sendHuiSwitch (0x0f, 4, looping);
            }
        }
    }

    void MainComponent::refreshMidiClockOutput()
    {
        const auto wanted = settings.getMidiClockOutputIdentifier();
        const bool enabled = settings.getMidiClockOutputEnabled()
                          && ! settings.getMidiClockInputEnabled();
        bool available = false;
        for (const auto& device : juce::MidiOutput::getAvailableDevices())
            if (device.identifier == wanted)
                available = true;

        if (! enabled || wanted.isEmpty() || ! available)
        {
            midiClockOutput.setEnabled (false);
            if (midiClockOutput.getDeviceIdentifier().isNotEmpty())
                midiClockOutput.setDeviceIdentifier ({});
            return;
        }

        bool opened = midiClockOutput.hasOpenDevice()
                      && midiClockOutput.getDeviceIdentifier() == wanted;
        if (! opened)
            opened = midiClockOutput.setDeviceIdentifier (wanted);
        midiClockOutput.setMachineControlFrameRate (
            settings.getMidiMachineControlFrameRate());
        midiClockOutput.setEnabled (opened);
        publishMidiClockTransport();
    }

    void MainComponent::refreshMidiClockInput()
    {
        const auto wanted = settings.getMidiClockInputIdentifier();
        bool available = false;
        for (const auto& device : juce::MidiInput::getAvailableDevices())
            if (device.identifier == wanted)
                available = true;

        const bool active = settings.getMidiClockInputEnabled()
                         && wanted.isNotEmpty() && available;
        if (active)
            midiClockOutput.setEnabled (false); // follower and master roles are exclusive
        midiClockInputDeviceHash.store (active ? wanted.hashCode64() : 0,
                                        std::memory_order_release);

        // A device/role change invalidates queued messages from the old master.
        int s1, n1, s2, n2;
        midiSyncFifo.prepareToRead (midiSyncFifo.getNumReady(), s1, n1, s2, n2);
        midiSyncFifo.finishedRead (n1 + n2);
        midiClockFollower.reset();
        mtcDecoder.reset();
        pendingMidiSongPosition = -1;
        lastExternalTempoBpm = 0.0;
        if (! active && (externalClockTransportRunning || externalMtcRunning
                         || externalMachineTransportRunning))
        {
            if (engine.isRecording())
                stopRecordingAndPlaceTake();
            engine.stop();
        }
        externalClockTransportRunning = false;
        externalMtcRunning = false;
        externalMachineTransportRunning = false;
        mmcShuttleDirection = 0;
    }

    void MainComponent::publishMidiClockTransport()
    {
        const double seconds = engine.getPlayheadSeconds();
        const auto tempo = model.tempoMap();
        const double quarter = tempo.toQuarters (seconds);
        midiClockOutput.updateTransport (engine.isPlaying(), engine.isRecording(), seconds, quarter,
                                         tempo.bpmAtQuarter (quarter));
    }

    void MainComponent::refreshAbletonLink()
    {
        int requestedMode = settings.getAbletonLinkMode();
        if (requestedMode > 0 && model.tempoPoints().getNumChildren() > 1)
        {
            requestedMode = 0;
            settings.setAbletonLinkMode (0);
            statusLabel.setText (
                "Ableton Link disabled - this project has a tempo map.",
                dontSendNotification);
        }

        abletonLink.setMode (static_cast<AbletonLinkSync::Mode> (requestedMode),
                             model.getBpm());
        const auto state = abletonLink.snapshot();
        if (requestedMode > 0 && state.peers == 0)
            abletonLink.requestTempo (model.getBpm());
        lastLinkTempoBpm = 0.0;
        lastLinkTransportGeneration = state.transportGeneration;
        lastLinkPeerCount = state.peers;
    }

    void MainComponent::publishAbletonLinkTransport()
    {
        if (! abletonLink.isEnabled())
            return;

        const double seconds = engine.getPlayheadSeconds();
        const auto tempo = model.tempoMap();
        const double quarter = tempo.toQuarters (seconds);
        const double quantum = model.timeSignatureMap().quartersPerBarAt (quarter);
        abletonLink.requestTransport (engine.isPlaying(), quarter, quantum);
    }

    void MainComponent::drainAbletonLink()
    {
        if (! abletonLink.isEnabled())
            return;

        if (model.tempoPoints().getNumChildren() > 1)
        {
            settings.setAbletonLinkMode (0);
            abletonLink.setMode (AbletonLinkSync::Mode::off, model.getBpm());
            statusLabel.setText (
                "Ableton Link disabled - tempo-map projects need a live overlay before "
                "external tempo can remain non-destructive.", dontSendNotification);
            return;
        }

        const auto state = abletonLink.snapshot();
        const double nowMs = Time::getMillisecondCounterHiRes();
        if (state.tempo >= 20.0 && state.tempo <= 999.0
            && std::abs (state.tempo - model.getBpm()) >= 0.01
            && (lastLinkTempoBpm == 0.0 || nowMs - lastLinkTempoApplyMs >= 250.0))
        {
            model.undo.beginNewTransaction ("Follow Ableton Link tempo");
            model.setBpm (state.tempo);
            lastLinkTempoBpm = state.tempo;
            lastLinkTempoApplyMs = nowMs;
        }

        if (abletonLink.followsTransport()
            && state.transportGeneration != lastLinkTransportGeneration)
        {
            lastLinkTransportGeneration = state.transportGeneration;
            if (state.playing && ! engine.isPlaying())
            {
                engine.play();
                statusLabel.setText ("Ableton Link transport started.",
                                     dontSendNotification);
            }
            else if (! state.playing && engine.isPlaying())
            {
                if (engine.isRecording())
                    stopRecordingAndPlaceTake();
                engine.stop();
                statusLabel.setText ("Ableton Link transport stopped.",
                                     dontSendNotification);
            }
        }

        // Link shares beat phase, not an absolute song position. Correct to the
        // phase-equivalent beat nearest the current arrangement location, which
        // preserves loops and deliberate seeks while preventing audible drift.
        if (state.peers > 0 && engine.isPlaying())
        {
            const auto tempo = model.tempoMap();
            const double actualQuarter = tempo.toQuarters (engine.getPlayheadSeconds());
            const double desiredQuarter = AbletonLinkSync::nearestPhaseAlignedBeat (
                state.beat, actualQuarter, state.quantum);
            if (std::abs (desiredQuarter - actualQuarter) > 0.125)
                engine.seekSeconds (tempo.toSeconds (juce::jmax (0.0, desiredQuarter)));
        }

        if (state.peers != lastLinkPeerCount)
        {
            lastLinkPeerCount = state.peers;
            statusLabel.setText (
                state.peers == 0 ? "Ableton Link enabled - waiting for peers."
                                 : "Ableton Link connected to " + String ((int) state.peers)
                                       + (state.peers == 1 ? " peer." : " peers."),
                dontSendNotification);
        }
    }

    void MainComponent::drainMidiClockInput()
    {
        if (midiSyncOverflowed.exchange (false, std::memory_order_relaxed))
        {
            midiClockFollower.reset();
            statusLabel.setText (
                "MIDI Clock overload - reacquiring external tempo lock.",
                dontSendNotification);
        }

        int s1, n1, s2, n2;
        midiSyncFifo.prepareToRead (midiSyncFifo.getNumReady(), s1, n1, s2, n2);
        const auto activeDeviceHash = midiClockInputDeviceHash.load (std::memory_order_acquire);
        const auto consume = [this] (const MidiSyncEvent& event)
        {
            switch (event.type)
            {
                case MidiSyncEventType::clock:
                    midiClockFollower.pushClock (event.timestampMs);
                    if (externalClockTransportRunning)
                        ++externalClockPulses;
                    break;

                case MidiSyncEventType::songPosition:
                    pendingMidiSongPosition = juce::jlimit (0, 0x3fff, event.value);
                    if (! externalClockTransportRunning)
                    {
                        const double quarter = pendingMidiSongPosition / 4.0;
                        engine.seekSeconds (model.tempoMap().toSeconds (quarter));
                    }
                    break;

                case MidiSyncEventType::start:
                    if (midiClockFollower.hasTimedOut (event.timestampMs))
                        midiClockFollower.reset();
                    pendingMidiSongPosition = 0;
                    externalClockBaseQuarter = 0.0;
                    externalClockPulses = 0;
                    externalClockRunStartedMs = event.timestampMs;
                    externalClockTransportRunning = true;
                    mmcShuttleDirection = 0;
                    engine.seekSeconds (0.0);
                    engine.play();
                    statusLabel.setText ("Following MIDI Clock transport - acquiring tempo lock.",
                                         dontSendNotification);
                    break;

                case MidiSyncEventType::continuePlaying:
                {
                    if (midiClockFollower.hasTimedOut (event.timestampMs))
                        midiClockFollower.reset();
                    const auto tempo = model.tempoMap();
                    externalClockBaseQuarter = pendingMidiSongPosition >= 0
                        ? pendingMidiSongPosition / 4.0
                        : tempo.toQuarters (engine.getPlayheadSeconds());
                    externalClockPulses = 0;
                    externalClockRunStartedMs = event.timestampMs;
                    if (pendingMidiSongPosition >= 0)
                        engine.seekSeconds (tempo.toSeconds (externalClockBaseQuarter));
                    pendingMidiSongPosition = -1;
                    externalClockTransportRunning = true;
                    mmcShuttleDirection = 0;
                    engine.play();
                    statusLabel.setText ("Following MIDI Clock transport - acquiring tempo lock.",
                                         dontSendNotification);
                    break;
                }

                case MidiSyncEventType::stop:
                    if (engine.isRecording())
                        stopRecordingAndPlaceTake();
                    engine.stop();
                    externalClockTransportRunning = false;
                    externalMtcRunning = false;
                    externalMachineTransportRunning = false;
                    mtcDecoder.reset();
                    mmcShuttleDirection = 0;
                    externalClockPulses = 0;
                    pendingMidiSongPosition = -1;
                    statusLabel.setText ("External MIDI Clock stopped.",
                                         dontSendNotification);
                    break;

                case MidiSyncEventType::mmcPlay:
                    mmcShuttleDirection = 0;
                    externalMachineTransportRunning = true;
                    engine.play();
                    statusLabel.setText ("MMC Play received.", dontSendNotification);
                    break;

                case MidiSyncEventType::mmcStop:
                case MidiSyncEventType::mmcPause:
                    if (engine.isRecording())
                        stopRecordingAndPlaceTake();
                    engine.stop();
                    externalClockTransportRunning = false;
                    externalMtcRunning = false;
                    externalMachineTransportRunning = false;
                    mtcDecoder.reset();
                    mmcShuttleDirection = 0;
                    statusLabel.setText (
                        event.type == MidiSyncEventType::mmcPause
                            ? "MMC Pause received." : "MMC Stop received.",
                        dontSendNotification);
                    break;

                case MidiSyncEventType::mmcRecordStart:
                    mmcShuttleDirection = 0;
                    if (! engine.isRecording())
                        toggleRecord();
                    statusLabel.setText (
                        ! engine.isRecording() ? "MMC Record ignored - arm a track first."
                        : engine.isPlaying() ? "MMC Record Strobe - recording."
                                             : "MMC Record Strobe - armed for external Play.",
                        dontSendNotification);
                    break;

                case MidiSyncEventType::mmcRecordStop:
                    if (engine.isRecording())
                        stopRecordingAndPlaceTake();
                    statusLabel.setText ("MMC Record Exit received; transport continues.",
                                         dontSendNotification);
                    break;

                case MidiSyncEventType::mmcFastForward:
                case MidiSyncEventType::mmcRewind:
                    if (engine.isRecording())
                    {
                        statusLabel.setText ("MMC shuttle ignored while recording.",
                                             dontSendNotification);
                        break;
                    }
                    engine.stop();
                    externalClockTransportRunning = false;
                    externalMachineTransportRunning = false;
                    mmcShuttleDirection = event.type == MidiSyncEventType::mmcFastForward ? 1 : -1;
                    lastMmcShuttleMs = event.timestampMs;
                    statusLabel.setText (
                        event.type == MidiSyncEventType::mmcFastForward
                            ? "MMC Fast Forward." : "MMC Rewind.",
                        dontSendNotification);
                    break;

                case MidiSyncEventType::mmcLocate:
                {
                    if (engine.isRecording() && engine.isPlaying())
                        stopRecordingAndPlaceTake();
                    mmcShuttleDirection = 0;
                    const transport_time::Timecode tc {
                        (event.value >> 24) & 0xff,
                        (event.value >> 16) & 0xff,
                        (event.value >> 8) & 0xff,
                        event.value & 0xff
                    };
                    const auto rate = static_cast<transport_time::FrameRate> (
                        settings.getMidiMachineControlFrameRate());
                    const double destination = transport_time::secondsFromTimecode (tc, rate);
                    engine.seekSeconds (destination);
                    pendingMidiSongPosition = -1;
                    statusLabel.setText (
                        "MMC Locate -> " + transport_time::smpte (destination, rate),
                        dontSendNotification);
                    break;
                }

                case MidiSyncEventType::mtcQuarterFrame:
                {
                    const auto estimate = mtcDecoder.push (event.value, event.aux);
                    if (event.value != 7 || ! estimate.locked)
                        break;

                    const auto rate = static_cast<transport_time::FrameRate> (
                        juce::jlimit (0, 3, estimate.timecode.rateIndex));
                    const transport_time::Timecode tc {
                        estimate.timecode.hours, estimate.timecode.minutes,
                        estimate.timecode.seconds, estimate.timecode.frames
                    };
                    double destination = transport_time::secondsFromTimecode (tc, rate)
                                       + 2.0 / transport_time::exactFramesPerSecond (rate);
                    destination = std::fmod (destination, 86400.0);
                    lastMtcMessageMs = event.timestampMs;

                    if (! externalMtcRunning)
                    {
                        engine.seekSeconds (destination);
                        engine.play();
                        externalMtcRunning = true;
                        statusLabel.setText (
                            "MTC locked at " + transport_time::frameRateName (rate) + ".",
                            dontSendNotification);
                    }
                    else
                    {
                        const double tolerance = juce::jmax (
                            0.08, 3.0 / transport_time::exactFramesPerSecond (rate));
                        if (std::abs (engine.getPlayheadSeconds() - destination) > tolerance)
                            engine.seekSeconds (destination);
                    }
                    break;
                }

                case MidiSyncEventType::mtcFullFrame:
                {
                    if (engine.isRecording() && engine.isPlaying())
                        stopRecordingAndPlaceTake();
                    mtcDecoder.reset();
                    externalMtcRunning = false;
                    const auto rate = static_cast<transport_time::FrameRate> (
                        juce::jlimit (0, 3, event.aux));
                    const transport_time::Timecode tc {
                        (event.value >> 24) & 0xff,
                        (event.value >> 16) & 0xff,
                        (event.value >> 8) & 0xff,
                        event.value & 0xff
                    };
                    const double destination = transport_time::secondsFromTimecode (tc, rate);
                    engine.seekSeconds (destination);
                    statusLabel.setText (
                        "MTC full-frame locate -> " + transport_time::smpte (destination, rate),
                        dontSendNotification);
                    break;
                }
            }
        };
        for (int i = 0; i < n1; ++i)
        {
            const auto& event = midiSyncEvents[(size_t) (s1 + i)];
            if (activeDeviceHash != 0 && event.deviceHash == activeDeviceHash)
                consume (event);
        }
        for (int i = 0; i < n2; ++i)
        {
            const auto& event = midiSyncEvents[(size_t) (s2 + i)];
            if (activeDeviceHash != 0 && event.deviceHash == activeDeviceHash)
                consume (event);
        }
        midiSyncFifo.finishedRead (n1 + n2);

        const double nowMs = Time::getMillisecondCounterHiRes();
        if (mmcShuttleDirection != 0)
        {
            const double elapsedSeconds = juce::jlimit (
                0.0, 0.1, (nowMs - lastMmcShuttleMs) * 0.001);
            engine.seekSeconds (juce::jmax (
                0.0, engine.getPlayheadSeconds()
                    + mmcShuttleDirection * 4.0 * elapsedSeconds));
            lastMmcShuttleMs = nowMs;
        }
        const auto estimate = midiClockFollower.current();
        if (estimate.locked
            && (lastExternalTempoBpm == 0.0
                || (nowMs - lastExternalTempoApplyMs >= 500.0
                    && std::abs (estimate.bpm - model.getBpm()) >= 0.1)))
        {
            model.undo.beginNewTransaction ("Follow MIDI Clock tempo");
            model.setBpm (estimate.bpm);
            lastExternalTempoBpm = estimate.bpm;
            lastExternalTempoApplyMs = nowMs;
            statusLabel.setText (
                "MIDI Clock locked at " + String (estimate.bpm, 2) + " BPM ("
                    + String (juce::roundToInt (estimate.confidence * 100.0)) + "% confidence).",
                dontSendNotification);
        }

        if (externalClockTransportRunning && estimate.locked)
        {
            const double expectedQuarter = externalClockBaseQuarter
                                         + (double) externalClockPulses / 24.0;
            const auto tempo = model.tempoMap();
            const double actualQuarter = tempo.toQuarters (engine.getPlayheadSeconds());
            if (std::abs (expectedQuarter - actualQuarter) > 0.25)
                engine.seekSeconds (tempo.toSeconds (expectedQuarter));
        }

        const double lastClockMs = midiClockFollower.lastClockTimestampMs();
        const bool clockLost = lastClockMs >= 0.0
            ? midiClockFollower.hasTimedOut (nowMs)
            : nowMs - externalClockRunStartedMs > 750.0;
        if (externalClockTransportRunning && clockLost)
        {
            externalClockTransportRunning = false;
            if (externalMtcRunning)
                statusLabel.setText (
                    "MIDI Clock lost - continuing absolute sync from MTC.",
                    dontSendNotification);
            else
            {
                if (engine.isRecording())
                    stopRecordingAndPlaceTake();
                engine.stop();
                statusLabel.setText (
                    "External MIDI Clock lost - transport stopped safely.",
                    dontSendNotification);
            }
        }

        if (externalMtcRunning && nowMs - lastMtcMessageMs > 250.0)
        {
            externalMtcRunning = false;
            mtcDecoder.reset();
            if (externalClockTransportRunning)
                statusLabel.setText (
                    "MTC lost - continuing musical sync from MIDI Clock.",
                    dontSendNotification);
            else
            {
                if (engine.isRecording())
                    stopRecordingAndPlaceTake();
                engine.stop();
                statusLabel.setText (
                    "MTC lost - transport stopped safely.",
                    dontSendNotification);
            }
        }
    }

    void MainComponent::configureMidiClockSync()
    {
        const auto outputs = juce::MidiOutput::getAvailableDevices();
        const auto inputs = juce::MidiInput::getAvailableDevices();
        juce::StringArray choices { "Off" };
        juce::StringArray identifiers { juce::String() };
        std::vector<int> roles { 0 }; // 0 off, 1 master/output, 2 follower/input
        const auto configuredOutput = settings.getMidiClockOutputIdentifier();
        const auto configuredInput = settings.getMidiClockInputIdentifier();
        int selectedId = 1;

        for (const auto& device : outputs)
        {
            choices.add ("Master -> " + device.name);
            identifiers.add (device.identifier);
            roles.push_back (1);
            if (settings.getMidiClockOutputEnabled()
                && device.identifier == configuredOutput)
                selectedId = choices.size();
        }
        if (settings.getMidiClockOutputEnabled()
            && configuredOutput.isNotEmpty() && selectedId == 1)
        {
            choices.add ("Master -> unavailable saved device");
            identifiers.add (configuredOutput);
            roles.push_back (1);
            selectedId = choices.size();
        }

        for (const auto& device : inputs)
        {
            choices.add ("Follow <- " + device.name);
            identifiers.add (device.identifier);
            roles.push_back (2);
            if (settings.getMidiClockInputEnabled()
                && device.identifier == configuredInput)
                selectedId = choices.size();
        }
        if (settings.getMidiClockInputEnabled()
            && configuredInput.isNotEmpty() && selectedId == 1)
        {
            choices.add ("Follow <- unavailable saved device");
            identifiers.add (configuredInput);
            roles.push_back (2);
            selectedId = choices.size();
        }

        auto* window = new AlertWindow (
            "External sync",
            "MIDI Master sends Clock, MTC, Song Position and MMC. MIDI Follow accepts those "
            "references. Ableton Link joins the local-network tempo/beat session; optional "
            "start-stop sync follows shared transport intent. External tempo follow requires "
            "one project tempo.",
            MessageBoxIconType::InfoIcon);
        window->addComboBox ("role", choices, "Role / device");
        window->getComboBoxComponent ("role")->setSelectedId (selectedId,
                                                               dontSendNotification);
        window->addComboBox ("link",
                             { "Off", "Tempo + phase", "Tempo + phase + start/stop" },
                             "Ableton Link");
        window->getComboBoxComponent ("link")->setSelectedId (
            settings.getAbletonLinkMode() + 1, dontSendNotification);
        window->addComboBox ("rate", { "24 fps", "25 fps", "29.97 drop-frame", "30 fps" },
                             "MTC / MMC rate");
        window->getComboBoxComponent ("rate")->setSelectedId (
            settings.getMidiMachineControlFrameRate() + 1, dontSendNotification);
        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));

        auto safe = Component::SafePointer<MainComponent> (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window, identifiers, roles] (int result)
            {
                const int choice = window->getComboBoxComponent ("role")->getSelectedId();
                const int rate = window->getComboBoxComponent ("rate")->getSelectedId() - 1;
                const int linkMode = window->getComboBoxComponent ("link")->getSelectedId() - 1;
                delete window;
                if (safe == nullptr || result == 0 || choice < 1 || choice > identifiers.size())
                    return;

                const auto identifier = identifiers[choice - 1];
                const int role = roles[(size_t) (choice - 1)];
                if (role == 2 && linkMode > 0)
                {
                    AlertWindow::showMessageBoxAsync (
                        MessageBoxIconType::WarningIcon, "Choose one tempo follower",
                        "MIDI Clock Follow and Ableton Link cannot both own project tempo and "
                        "phase. Link may be combined with MIDI Master output instead.");
                    return;
                }
                if ((role == 2 || linkMode > 0)
                    && safe->model.tempoPoints().getNumChildren() > 1)
                {
                    AlertWindow::showMessageBoxAsync (
                        MessageBoxIconType::WarningIcon, "Cannot follow external tempo",
                        "This project has a tempo map. External tempo follow currently requires "
                        "one project tempo so arrangement timing remains deterministic.");
                    return;
                }

                safe->settings.setMidiClockOutputEnabled (role == 1);
                safe->settings.setMidiClockInputEnabled (role == 2);
                safe->settings.setMidiMachineControlFrameRate (rate);
                safe->settings.setAbletonLinkMode (linkMode);
                if (role == 1)
                    safe->settings.setMidiClockOutputIdentifier (identifier);
                else if (role == 2)
                    safe->settings.setMidiClockInputIdentifier (identifier);
                safe->refreshMidiClockOutput();
                safe->refreshMidiClockInput();
                safe->refreshAbletonLink();

                if (linkMode > 0)
                    safe->statusLabel.setText (
                        linkMode == 2
                            ? "Ableton Link active - tempo, phase and start/stop sync."
                            : "Ableton Link active - tempo and phase sync.",
                        dontSendNotification);
                else if (role == 0)
                    safe->statusLabel.setText ("External sync disabled.",
                                               dontSendNotification);
                else if (role == 1 && safe->midiClockOutput.hasOpenDevice())
                    safe->statusLabel.setText (
                        "MIDI master active - Clock, MTC, SPP and MMC transport/Locate.",
                        dontSendNotification);
                else if (role == 2
                         && safe->midiClockInputDeviceHash.load (std::memory_order_acquire) != 0)
                    safe->statusLabel.setText (
                        "Following MIDI sync - waiting for Clock, MTC or MMC.",
                        dontSendNotification);
                else
                    safe->statusLabel.setText (
                        "MIDI Clock device is unavailable; the selection will reconnect on hot-plug.",
                        dontSendNotification);
            }), false);
    }

    int MainComponent::computeLiveTargetTrack() const
    {
        if (editor.isVisible() && editor.getClip().isValid())
            if (auto track = model.trackForClip (editor.getClip()); track.isValid())
                return model.tracks().indexOf (track);   // works for Dumpster slots too

        auto selected = model.tracks().getChild (timeline.getSelectedTrackIndex());
        if (selected.isValid() && selected[ids::kind].toString() == "midi")
            return timeline.getSelectedTrackIndex();
        return -1;
    }

    void MainComponent::showEditor (juce::ValueTree midiClip)
    {
        // Timeline multi-selection is meaningful only when the clip being
        // opened belongs to it. Session-launcher slots also arrive here, and
        // must not accidentally inherit a stale arrangement selection.
        auto selected = timeline.getSelectedClips();
        if (! selected.contains (midiClip))
            selected.clearQuick();
        editor.setClips (midiClip, selected);
        // Push the CURRENT loop region: onLoopChanged only fires when the loop
        // changes, so an editor opened after one was set would show none.
        editor.setLoopRegion (loopOnCache, loopStartCache, loopEndCache);
        // Opening a clip surfaces the editor in the dock's Piano-roll tab. If
        // we're off in the Mix view, come back to Arrange so it's visible.
        if (currentView == ShellView::mix)
            setView (ShellView::arrange);
        if (dockCollapsed && ! isDockPanelDetached (1))
            setDockCollapsed (false);
        setBottomTab (1);
    }

    // The MIDI editor keeps whatever clip was last opened; nothing reacted to
    // the selected track changing. Select another track, switch back to the
    // editor and you were still pointed at the previous track's clip, so notes
    // drawn here landed on a track you were no longer looking at. Called when
    // the user turns their attention to the editor (dock tab or Edit view),
    // never mid-gesture, so a selection drag cannot pull the clip out from
    // under an edit in progress.
    void MainComponent::syncEditorToSelectedTrack()
    {
        const auto clip = editor.getClip();
        if (! clip.isValid())
            return;

        // trackForClip resolves Dumpster slots as well as timeline clips.
        const auto owner = model.trackForClip (clip);
        const auto selected = model.tracks().getChild (timeline.getSelectedTrackIndex());
        if (! owner.isValid() || ! selected.isValid() || owner == selected)
            return;

        editor.setClips ({}, {});
        statusLabel.setText (
            "MIDI editor cleared: " + selected[ids::name].toString()
                + " is selected, and the open clip belongs to "
                + owner[ids::name].toString() + ".",
            juce::dontSendNotification);
    }

    void MainComponent::hideEditor()
    {
        // The editor's Close button: drop back to the mixer (or out of the
        // full Edit view), keeping the dock populated.
        if (isDockPanelDetached (1))
            redockDockPanel (1, false);
        if (currentView == ShellView::edit)
            setView (ShellView::arrange);
        setBottomTab (0);
        grabKeyboardFocus();   // space bar keeps working after Close
    }

    // ── Shell view management ─────────────────────────────────────────────────────
    void MainComponent::setView (ShellView v)
    {
        const int panel = v == ShellView::mix ? 0 : v == ShellView::edit ? 1 : -1;
        if (panel >= 0 && isDockPanelDetached (panel))
        {
            detachedDockWindows[(size_t) panel]->setVisible (true);
            detachedDockWindows[(size_t) panel]->toFront (true);
            syncRail();
            statusLabel.setText (panel == 0 ? "Mixer is open in its detached window."
                                            : "MIDI editor is open in its detached window.",
                                 dontSendNotification);
            return;
        }
        currentView = v;
        updateShellVisibility();
        resized();
        grabKeyboardFocus();
    }

    void MainComponent::setBottomTab (int tab)
    {
        if (isDockPanelDetached (tab))
        {
            detachedDockWindows[(size_t) tab]->setVisible (true);
            detachedDockWindows[(size_t) tab]->toFront (true);
            dockTabs.setSelected (bottomTab);
            return;
        }
        bottomTab = tab;
        dockTabs.setSelected (tab);
        saveDockState();
        updateShellVisibility();
        resized();
    }

    void MainComponent::setDockCollapsed (bool collapsed)
    {
        dockCollapsed = collapsed;
        refreshDockCollapseButton();
        saveDockState();
        updateShellVisibility();
        resized();
    }

    void MainComponent::refreshDockCollapseButton()
    {
        dockCollapseButton.setIcon (juce::Drawable::parseSVGPath (dockCollapsed ? "M6 15l6-6 6 6" : "M6 9l6 6 6-6"));
        dockCollapseButton.setTitle (dockCollapsed ? "Open the dock" : "Collapse the dock");
        dockCollapseButton.setTooltip (dockCollapsed ? "Open the dock" : "Collapse the dock to its bar");
    }

    void MainComponent::saveDockState()
    {
        settings.setDockState (bottomTab, dockSplit, dockCollapsed);
    }

    void MainComponent::setDockSplit (bool on)
    {
        if (on && (isDockPanelDetached (0) || isDockPanelDetached (1)))
            return;
        dockSplit = on;
        dockSplitButton.setToggleState (on, juce::dontSendNotification);
        saveDockState();
        updateShellVisibility();
        resized();
        grabKeyboardFocus();
    }


    void MainComponent::savePanelSizes()
    {
        settings.setPanelSizes (browserW, 150, dockH);
    }

    bool MainComponent::isDockPanelDetached (int index) const
    {
        return index >= 0 && index < (int) detachedDockWindows.size()
            && detachedDockWindows[(size_t) index] != nullptr;
    }

    Component& MainComponent::dockPanelComponent (int index)
    {
        if (index == 1) return editor;
        if (index == 2) return launcher;
        return mixer;
    }

    bool MainComponent::hasDockedPanel() const
    {
        std::array<bool, 3> detached {};
        for (int i = 0; i < 3; ++i)
            detached[(size_t) i] = isDockPanelDetached (i);
        return chooseDockedPanel (detached, bottomTab) >= 0;
    }

    void MainComponent::syncDockPanelControls()
    {
        for (int i = 0; i < 3; ++i)
            dockTabs.setSegmentVisible (i, dockPanelIsAvailable (i)
                                           && ! isDockPanelDetached (i));

        int count = 0;
        std::array<bool, 3> detached {};
        for (int i = 0; i < 3; ++i)
        {
            detached[(size_t) i] = isDockPanelDetached (i);
            if (detached[(size_t) i]) ++count;
        }
        dockPanelsButton.setButtonText (count > 0 ? "Panels " + String (count) : "Panels");

        const int selected = chooseDockedPanel (detached, bottomTab);
        bottomTab = selected;
        dockTabs.setSelected (selected);

        if (dockSplit && (isDockPanelDetached (0) || isDockPanelDetached (1)))
        {
            dockSplit = false;
            dockSplitButton.setToggleState (false, dontSendNotification);
        }
    }

    void MainComponent::showDockPanelsMenu()
    {
        transportBar.buildDockPanelsMenu().showMenuAsync (
            PopupMenu::Options().withTargetComponent (&dockPanelsButton),
            [safe = Component::SafePointer<MainComponent> (this)] (int result)
            {
                if (safe != nullptr && result != 0)
                    safe->transportBar.handleMenuResult (result);
            });
    }

    void MainComponent::toggleDetachedDockPanel (int index)
    {
        if (! dockPanelIsAvailable (index))
            return;
        if (isDockPanelDetached (index)) redockDockPanel (index);
        else                             detachDockPanel (index);
    }

    void MainComponent::detachDockPanel (int index)
    {
        if (! dockPanelIsAvailable (index) || isDockPanelDetached (index))
            return;

        if (dockSplit && (index == 0 || index == 1))
            setDockSplit (false);
        if ((index == 0 && currentView == ShellView::mix)
            || (index == 1 && currentView == ShellView::edit))
        {
            currentView = ShellView::arrange;
        }

        auto& panel = dockPanelComponent (index);
        const String names[] { "Mixer", "MIDI editor", "Dumpster" };
        const auto mainOnScreen = localAreaToGlobal (getLocalBounds());
        const int width  = index == 2 ? 760 : 900;
        const int height = index == 0 ? 430 : 620;
        const auto fallback = juce::Rectangle<int> (width, height).withCentre (mainOnScreen.getCentre())
            .translated (index * 26, index * 22);

        auto window = std::make_unique<DetachedDockWindow> (
            names[index], panel, fallback, settings.getDockPanelWindowState (index),
            [safe = Component::SafePointer<MainComponent> (this), index]
            {
                if (safe != nullptr) safe->redockDockPanel (index);
            },
            [safe = Component::SafePointer<MainComponent> (this), index] (String state)
            {
                if (safe != nullptr) safe->settings.setDockPanelWindowState (index, state);
            });
        window->onUnhandledKey = [safe = Component::SafePointer<MainComponent> (this)] (const KeyPress& key)
        {
            return safe != nullptr && safe->keyPressed (key);
        };
        window->onKeyStateChanged = [safe = Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr) safe->pollQwertyKeys();
        };
        detachedDockWindows[(size_t) index] = std::move (window);
        settings.setDockPanelDetached (index, true);
        syncDockPanelControls();
        updateShellVisibility();
        resized();
        statusLabel.setText (names[index] + " detached. Close its window or choose Re-dock to return it.",
                             dontSendNotification);
    }

    void MainComponent::redockDockPanel (int index, bool focusPanel)
    {
        if (! isDockPanelDetached (index))
            return;

        // The window publishes debounced geometry while moving and one final
        // state before this callback. Destroying the wrapper releases (but
        // never deletes) the panel.
        detachedDockWindows[(size_t) index].reset();
        addAndMakeVisible (dockPanelComponent (index));
        settings.setDockPanelDetached (index, false);
        syncDockPanelControls();
        if (focusPanel && dockPanelIsAvailable (index))
        {
            currentView = ShellView::arrange;
            bottomTab = index;
            dockTabs.setSelected (index);
        }
        updateShellVisibility();
        resized();
        if (focusPanel)
            statusLabel.setText (index == 0 ? "Mixer returned to the dock."
                                : index == 1 ? "MIDI editor returned to the dock."
                                             : "Dumpster returned to the dock.",
                                 dontSendNotification);
    }

    void MainComponent::redockAllDockPanels()
    {
        for (int i = 0; i < 3; ++i)
            redockDockPanel (i, false);
        setView (ShellView::arrange);
        if (bottomTab < 0) setBottomTab (0);
        statusLabel.setText ("All panels returned to the main dock.", dontSendNotification);
    }

    void MainComponent::restoreDetachedDockPanels()
    {
        if (dockPanelsRestored) return;
        dockPanelsRestored = true;
        for (int i = 0; i < 3; ++i)
            if (settings.getDockPanelDetached (i))
                detachDockPanel (i);
    }

    void MainComponent::applyThemeChoice (int themeId)
    {
        themeId = theme::canonicalThemeId (themeId);
        theme::applyTheme (static_cast<theme::ThemeId> (themeId));
        if (auto* lf = dynamic_cast<DishSoapLookAndFeel*> (&LookAndFeel::getDefaultLookAndFeel()))
            lf->refreshColours();
        settings.setThemeId (themeId);
        refreshAgentIndicator();
        sendLookAndFeelChange();   // children re-pull any cached colours
        for (auto& window : detachedDockWindows)
            if (window != nullptr)
            {
                window->sendLookAndFeelChange();
                window->repaint();
            }
        for (auto& [nodeId, window] : pluginWindows)
            if (window != nullptr)
            {
                juce::ignoreUnused (nodeId);
                window->sendLookAndFeelChange();
                window->repaint();
            }
        repaint();
        grabKeyboardFocus();
    }

    // Re-apply colours we cached via setColour at construction (paint()-based
    // surfaces update from the live tokens on their own when repainted).
    void MainComponent::lookAndFeelChanged()
    {
        dockSplitButton.setColour (TextButton::buttonOnColourId, c::accent);
        dockSplitButton.setColour (TextButton::textColourOnId, c::accentInk);
        rail.repaint();
        toast.repaint();
        repaint();
    }

    // Show/hide children for the active view. The mixer and editor are "active"
    // either as the Arrange dock's selected tab or as their own full-screen view.
    void MainComponent::toggleDistractionFree()
    {
        distractionFree = ! distractionFree;

        if (distractionFree)
        {
            dfBrowserW      = browserW;
            dfInspectorOpen = inspectorOpen;
            browserW        = 0;
            inspectorOpen   = false;
            setView (ShellView::arrange);   // the surface this mode is FOR
            statusLabel.setText ("Distraction-free - the same key brings the panels back.",
                                 dontSendNotification);
        }
        else
        {
            browserW      = dfBrowserW;
            inspectorOpen = dfInspectorOpen;
        }

        updateShellVisibility();
        resized();
        grabKeyboardFocus();
    }

    void MainComponent::syncInspectorToSelection (bool force)
    {
        const int selectedIndex = timeline.getSelectedTrackIndex();
        auto selected = model.tracks().getChild (selectedIndex);
        mixer.setSelectedTrack (selected);

        const auto actualSelectedId = selected.isValid()
            ? selected[ids::id].toString() : juce::String();
        if (inspectingMaster && actualSelectedId != masterAnchorTrackId)
            inspectingMaster = false;

        if (! inspectorOpen)
            return;

        auto inspected = inspectingMaster ? model.master() : selected;
        const auto selectedId = inspectingMaster ? juce::String ("master")
            : selected.isValid() ? selected[ids::id].toString() : juce::String();

        if (force || selectedId != lastInspectId)
        {
            lastInspectId = selectedId;
            inspector.setTrack (inspected);
        }
    }

    void MainComponent::selectTrackFromMixer (ValueTree track)
    {
        if (! track.isValid())
            return;
        inspectingMaster = false;
        timeline.selectTrack (track);
        syncInspectorToSelection (true);
    }

    void MainComponent::focusDevicesForTrack (ValueTree track)
    {
        inspectingMaster = false;
        selectTrackFromMixer (track);
        inspectorOpen = true;
        settings.setInspectorOpen (true);
        syncInspectorToSelection (true);
        updateShellVisibility();
        resized();
        statusLabel.setText ("Devices: " + track[ids::name].toString(),
                             dontSendNotification);
    }

    void MainComponent::focusDevicesForMaster()
    {
        inspectingMaster = true;
        const auto selected = model.tracks().getChild (timeline.getSelectedTrackIndex());
        masterAnchorTrackId = selected.isValid()
            ? selected[ids::id].toString() : juce::String();
        inspectorOpen = true;
        settings.setInspectorOpen (true);
        syncInspectorToSelection (true);
        updateShellVisibility();
        resized();
        statusLabel.setText ("Devices: Master", dontSendNotification);
    }

    void MainComponent::updateShellVisibility (bool animate)
    {
        const bool arrange = currentView == ShellView::arrange;
        const bool mix     = currentView == ShellView::mix;
        const bool edit    = currentView == ShellView::edit;

        // Split shows both dock panels at once. With it on, the tab selector is
        // irrelevant (both show), so we hide it.
        const bool split = arrange && dockSplit
            && ! isDockPanelDetached (0) && ! isDockPanelDetached (1);

        // The left column (browser + inspector) lives in both Arrange and Mix.
        const bool leftCol = SidebarLayout::belongsToView (static_cast<int> (currentView));

        // Bind before making the panel visible so the first painted frame has
        // the correct selected track instead of an empty/stale device chain.
        syncInspectorToSelection();

        // The big work surfaces fade in when they appear (subtle motion instead
        // of a teleport); small chrome (tabs, resizers, buttons) still snaps.
        std::vector<juce::Component*> appeared;
        const bool animateAppearing = animate
            && SidebarLayout::canAnimateFirstShow (getWidth(), getHeight());
        auto show = [&appeared, animateAppearing] (juce::Component& comp, bool on)
        {
            if (animateAppearing && on && ! comp.isVisible())
                appeared.push_back (&comp);
            comp.setVisible (on);
        };

        show (timeline, arrange);
        timelineToolbar.setVisible (arrange);
        show (browser, SidebarLayout::soundsVisible (
            static_cast<int> (currentView), inspectorOpen, distractionFree));
        dockTabs.setVisible (arrange && ! split && ! distractionFree && hasDockedPanel());
        dockPanelsButton.setVisible (arrange && ! distractionFree);
        dockCollapseButton.setVisible (arrange && ! distractionFree);
        dockSplitButton.setVisible (arrange && ! distractionFree
                                    && ! isDockPanelDetached (0) && ! isDockPanelDetached (1));

        browserResizer.setVisible (leftCol && ! distractionFree);
        dockResizer.setVisible    (arrange && ! distractionFree && hasDockedPanel() && ! dockCollapsed);
        dockSplitResizer.setVisible (split && ! distractionFree && ! dockCollapsed);

        // Track Inspector — toggled from the shell bar; shown in the left column.
        const bool showInspector = SidebarLayout::inspectorVisible (
            static_cast<int> (currentView), inspectorOpen, distractionFree);
        show (inspector, showInspector);
        keepSidePanelAboveWorkspace();
        syncRail();

        // Detached panels have a different parent. Their window owns visibility;
        // touching it here would make the live panel disappear inside that window.
        if (! isDockPanelDetached (0))
            show (mixer, ! distractionFree && (mix || (arrange && ! dockCollapsed && (split || bottomTab == 0))));
        if (! isDockPanelDetached (1))
            show (editor, ! distractionFree && (edit || (arrange && ! dockCollapsed && (split || bottomTab == 1))));
        if (! isDockPanelDetached (2))
            show (launcher, ! distractionFree
                            && arrange && ! dockCollapsed && ! split && bottomTab == 2);

        // Lay out FIRST so the fade animates in place at final bounds (callers
        // also call resized(); it's idempotent), then start the 140ms fades.
        if (! appeared.empty())
        {
            resized();
            for (auto* comp : appeared)
            {
                comp->setAlpha (0.0f);
                juce::Desktop::getInstance().getAnimator()
                    .animateComponent (comp, comp->getBounds(), 1.0f, 140, false, 1.0, 1.0);
            }
        }
    }

    // ── Audio thread ────────────────────────────────────────────────────────────
    void MainComponent::prepareToPlay (int samplesPerBlock, double sampleRate)
    {
        engine.prepare (sampleRate, samplesPerBlock);
        tone.prepare (sampleRate);
        const int outputLatency = deviceManager.getCurrentAudioDevice() != nullptr
            ? deviceManager.getCurrentAudioDevice()->getOutputLatencyInSamples() : 0;
        abletonLink.prepare (sampleRate, outputLatency);

        // Plugins must be (re)prepared on the message thread, then the
        // snapshot rebuilt so latencies are re-read. SafePointer: a device
        // change queued right before shutdown must not touch a dead component.
        MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), sampleRate, samplesPerBlock]
        {
            if (safe == nullptr) return;
            auto* self = safe.getComponent();
            self->hostSampleRate = sampleRate;
            self->hostBlockSize  = samplesPerBlock;
            self->sandboxRecovery.clear(); // a new device configuration gets one clean retry
            for (auto& [id, instance] : self->instances)
            {
                const auto node = self->model.getPluginNodeById (id);
                prepareHostedPlugin (*instance, sampleRate, samplesPerBlock,
                    node.isValid() && node[ids::slot].toString() == pluginslot::midifx,
                    node.isValid() && ProjectModel::getPluginSidechain (node).isNotEmpty(),
                    requestedPluginOutputs (self->model, id), true);
            }
            self->rebuildEngineState();
        });
    }

    void MainComponent::getNextAudioBlock (const AudioSourceChannelInfo& info)
    {
        // The device thread says who it is (once), so the message thread can
        // ask for realtime scheduling on its behalf where the kernel refused.
        realtime::noteDeviceThread();

        // During an offline export the renderer drives the engine on another
        // thread; the live callback must stay out of it and emit silence.
        if (exporting.load())
        {
            abletonLink.advanceAudioClock (info.numSamples);
            info.clearActiveBufferRegion();
            return;
        }

        const double projectBpm = linkProjectBpm.load (std::memory_order_relaxed);
        const double projectQuarter = engine.getPlayheadSeconds() * projectBpm / 60.0;
        abletonLink.processAudioBlock (
            info.numSamples, projectQuarter, linkQuantum.load (std::memory_order_relaxed));

        // On entry the buffer holds the DEVICE INPUT (AudioSourcePlayer copies
        // it in) — capture it before process() clears the buffer for output.
        AudioBuffer<float> inputBlock (info.buffer->getArrayOfWritePointers(),
                                       info.buffer->getNumChannels(),
                                       info.startSample, info.numSamples);
        engine.captureInput (inputBlock);
        info.clearActiveBufferRegion();

        const int outputChannels = info.buffer->getNumChannels();
        int mainOffset = monitorOutputOffset.load (std::memory_order_relaxed);
        if (mainOffset < 0 || mainOffset + 1 >= outputChannels)
            mainOffset = 0;
        const int mainChannels = juce::jmin (2, outputChannels - mainOffset);
        if (mainChannels <= 0)
            return;

        AudioBuffer<float> mainBlock (info.buffer->getArrayOfWritePointers() + mainOffset,
                                      mainChannels, info.startSample, info.numSamples);
        AudioBuffer<float> deviceOutBlock (info.buffer->getArrayOfWritePointers(),
                                           outputChannels, info.startSample, info.numSamples);

        const int cueOffset = cueOutputOffset.load (std::memory_order_relaxed);
        if (cueOffset >= 0 && cueOffset + 1 < outputChannels
            && ! outputrouting::pairsOverlap (mainOffset, cueOffset))
        {
            AudioBuffer<float> cueBlock (
                info.buffer->getArrayOfWritePointers() + cueOffset,
                2, info.startSample, info.numSamples);
            engine.process (mainBlock, &cueBlock, &deviceOutBlock, mainOffset, cueOffset);
        }
        else
        {
            engine.process (mainBlock, nullptr, &deviceOutBlock, mainOffset, -1);
        }
        // The tone is not part of the mix or its meters, but it is a monitor
        // signal: calibrated REF and DIM must affect it like the program audio.
        tone.process (mainBlock, engine.getMonitorOutputGain());
    }

    void MainComponent::releaseResources() {}

    void MainComponent::updateMonitorRouting()
    {
        int speakerOffset = 0;
        int headphoneOffset = -1;
        String deviceName;

        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            deviceName = device->getName();
            const auto active = device->getActiveOutputChannels();

            // Find the first genuinely available physical stereo pair. It is a
            // safe fallback for a profile whose interface was reconfigured.
            int fallbackSpeaker = -1;
            for (int physical = active.findNextSetBit (0);
                 physical >= 0;
                 physical = active.findNextSetBit (physical + 1))
            {
                if (active[physical + 1]
                    && outputrouting::compactPairOffset (active, physical) >= 0)
                {
                    fallbackSpeaker = physical;
                    break;
                }
            }

            const int speakerPhysical =
                settings.getMonitorSpeakerChannel (deviceName,
                                                   juce::jmax (0, fallbackSpeaker));
            speakerOffset = outputrouting::compactPairOffset (active, speakerPhysical);
            if (speakerOffset < 0)
                speakerOffset = outputrouting::compactPairOffset (active, fallbackSpeaker);
            if (speakerOffset < 0)
                speakerOffset = 0;

            const auto names = device->getOutputChannelNames();
            const int headphonePhysical =
                settings.getMonitorHeadphoneChannel (deviceName);
            headphoneOffset = outputrouting::compactPairOffset (active, headphonePhysical);
            if (outputrouting::pairsOverlap (speakerOffset, headphoneOffset))
                headphoneOffset = -1;
        }

        const bool wantsHeadphones = settings.getMonitorUseHeadphones();
        const bool usingHeadphones = wantsHeadphones && headphoneOffset >= 0;
        monitorOutputOffset.store (usingHeadphones ? headphoneOffset : speakerOffset,
                                   std::memory_order_relaxed);

        const bool reference = settings.getMonitorReferenceEnabled();
        engine.setMonitorReference (reference, settings.getMonitorReferenceDb (deviceName));
        mixer.setMonitorProfileState (usingHeadphones, reference);
    }

    void MainComponent::updateCueRouting()
    {
        int callbackOffset = -1;
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            const int wanted = settings.getCueOutputChannel();
            if (wanted >= 0)
            {
                const auto active = device->getActiveOutputChannels();
                const int wantedOffset = outputrouting::compactPairOffset (active, wanted);
                const int monitorOffset =
                    monitorOutputOffset.load (std::memory_order_relaxed);
                if (wantedOffset >= 0
                    && ! outputrouting::pairsOverlap (monitorOffset, wantedOffset))
                    callbackOffset = wantedOffset;
            }
        }
        cueOutputOffset.store (callbackOffset, std::memory_order_relaxed);
        engine.setCueGainDb (settings.getCueGainDb());
    }

    void MainComponent::updateMetronomeSettings()
    {
        const int subdivision = settings.getMetronomeSubdivision();
        const float levelDb = settings.getMetronomeLevelDb();
        const bool toCue = settings.getMetronomeToCue();
        engine.setMetronomeSubdivision (subdivision);
        engine.setMetronomeLevelDb (levelDb);
        engine.setMetronomeToCue (toCue);
        transportBar.setMetronomeOptions (subdivision, levelDb, toCue);
    }

    // ── Plugin hosting ──────────────────────────────────────────────────────────
    static String nativeStripKey (const ValueTree& owner,
                                  ProjectModel::NativeModule module)
    {
        const auto ownerId = owner.hasType (ids::Master)
            ? String ("master") : owner[ids::id].toString();
        const auto suffix = module == ProjectModel::NativeModule::eq ? ":eq"
                          : module == ProjectModel::NativeModule::compressor ? ":compressor"
                                                                            : ":limiter";
        return ownerId + suffix;
    }

    static ValueTree nativeStripOwnerForKey (ProjectModel& model, const String& key,
                                              ProjectModel::NativeModule& module)
    {
        String suffix;
        if (key.endsWith (":compressor"))
        {
            module = ProjectModel::NativeModule::compressor;
            suffix = ":compressor";
        }
        else if (key.endsWith (":limiter"))
        {
            module = ProjectModel::NativeModule::limiter;
            suffix = ":limiter";
        }
        else if (key.endsWith (":eq"))
        {
            module = ProjectModel::NativeModule::eq;
            suffix = ":eq";
        }
        else
            return {};

        const auto ownerId = key.dropLastCharacters (suffix.length());
        return ownerId == "master" ? model.master() : model.getTrackById (ownerId);
    }

    static void addNativeParameterAutomation (ProjectModel& model,
                                               const ValueTree& owner,
                                               ProjectModel::NativeModule module,
                                               AudioProcessor& processor,
                                               bool automationOff,
                                               PluginSlot& slot)
    {
        if (automationOff)
            return;

        std::map<int, PluginParamAuto> parameters;
        const auto& processorParameters = processor.getParameters();
        for (const auto lane : owner.getChildWithName (ids::Automation))
        {
            const auto ref = lane[ids::paramRef].toString();
            ProjectModel::NativeModule laneModule = ProjectModel::NativeModule::eq;
            String parameterId;
            if (! ProjectModel::parseNativeParamRef (ref, laneModule, parameterId)
                || laneModule != module)
                continue;

            int parameterIndex = -1;
            for (int index = 0; index < processorParameters.size(); ++index)
                if (auto* identified = dynamic_cast<AudioProcessorParameterWithID*> (
                        processorParameters[index]);
                    identified != nullptr && identified->paramID == parameterId)
                {
                    parameterIndex = index;
                    break;
                }
            if (parameterIndex < 0)
                continue;

            const bool trim = ProjectModel::isTrimParamRef (ref);
            auto [found, inserted] = parameters.try_emplace (parameterIndex);
            auto& automation = found->second;
            automation.paramIndex = parameterIndex;
            if (inserted)
                automation.baseValue = processorParameters[parameterIndex]->getValue();
            if (trim && lane.hasProperty (ids::baseValue))
                automation.baseValue = (float) lane[ids::baseValue];
            auto& points = trim ? automation.trimPoints : automation.points;
            for (const auto point : lane)
                points.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                    (float) point.getProperty (ids::curve, 0.0f) });
        }
        for (auto& [parameterIndex, automation] : parameters)
            if (! automation.points.empty() || ! automation.trimPoints.empty())
                slot.paramAutos.push_back (std::move (automation));
    }

    static void setNativeParameter (AudioProcessor& processor, const String& parameterId,
                                    float value)
    {
        for (auto* parameter : processor.getParameters())
            if (auto* identified = dynamic_cast<AudioProcessorParameterWithID*> (parameter);
                identified != nullptr && identified->paramID == parameterId)
            {
                if (auto* ranged = dynamic_cast<RangedAudioParameter*> (parameter))
                    parameter->setValueNotifyingHost (ranged->convertTo0to1 (value));
                return;
            }
    }

    void MainComponent::syncNativeStripProcessors()
    {
        std::set<String> wanted;
        auto sync = [this, &wanted] (ValueTree owner, ProjectModel::NativeModule module)
        {
            const auto node = ProjectModel::getNativeModule (owner, module);
            if (! node.isValid()) return;

            const auto key = nativeStripKey (owner, module);
            wanted.insert (key);
            auto [found, inserted] = nativeStripProcessors.try_emplace (key);
            auto& runtime = found->second;
            auto savedBlob = node[ids::blob].toString();
            const bool enabled = ProjectModel::getNativeModuleEnabled (owner, module);
            if (runtime.processor != nullptr && runtime.enabled != enabled)
            {
                // A pure power transition must preserve edits made in an open
                // native editor before publishing the fresh reset processor.
                // If the model blob already changed, this is a preset/undo
                // recall instead; never overwrite that authored destination
                // with the outgoing processor's state.
                if (savedBlob == runtime.stateBlob)
                {
                    MemoryBlock currentState;
                    runtime.processor->getStateInformation (currentState);
                    savedBlob = currentState.toBase64Encoding();
                    runtime.stateBlob = savedBlob;
                    model.setPluginStateBlob (node, savedBlob);
                }
                // Publish a fresh, reset processor for every bypass transition.
                // Retired engine snapshots keep the old shared instance alive,
                // so no processor is reset underneath the audio callback and
                // re-enabling cannot leak delayed audio or stale meter state.
                inspector.closeNativeEditor (false);
                closeNativeModuleWindow (key);
                pluginStateWatchers.erase (key);
                pluginParamWatchers.erase (key);
                runtime.retireProcessor();
            }
            // Recalling a legacy/default strip intentionally has no blob. If
            // this owner previously held edited native state, rebuild the
            // processor so "no saved state" means the documented defaults,
            // not whatever happened to be resident before the recall.
            if (runtime.processor != nullptr && savedBlob.isEmpty()
                && runtime.stateBlob.isNotEmpty())
            {
                inspector.closeNativeEditor (false);
                closeNativeModuleWindow (key);
                pluginStateWatchers.erase (key);
                pluginParamWatchers.erase (key);
                runtime = {};
            }
            if (inserted || runtime.processor == nullptr)
            {
                if (module == ProjectModel::NativeModule::eq)
                    runtime.processor = std::make_shared<EqProcessor>();
                else if (module == ProjectModel::NativeModule::compressor)
                    runtime.processor = std::make_shared<CompressorProcessor>();
                else
                    runtime.processor = std::make_shared<LimiterProcessor>();
                runtime.processor->setPlayHead (engine.pluginPlayHead());

                // The module tree supplies the deliberately gentle native-strip
                // defaults. The freely insertable bundled plugins keep their own
                // independent factory defaults.
                if (module == ProjectModel::NativeModule::compressor)
                {
                    setNativeParameter (*runtime.processor, "threshold",
                                        (float) node[ids::thresholdDb]);
                    setNativeParameter (*runtime.processor, "ratio", (float) node[ids::ratio]);
                    setNativeParameter (*runtime.processor, "attack", (float) node[ids::attackMs]);
                    setNativeParameter (*runtime.processor, "release", (float) node[ids::releaseMs]);
                    setNativeParameter (*runtime.processor, "knee", (float) node[ids::kneeDb]);
                    setNativeParameter (*runtime.processor, "makeup", (float) node[ids::makeupDb]);
                }
                else if (module == ProjectModel::NativeModule::limiter)
                {
                    setNativeParameter (*runtime.processor, "gain", (float) node[ids::inputGainDb]);
                    setNativeParameter (*runtime.processor, "ceiling", (float) node[ids::ceilingDb]);
                    setNativeParameter (*runtime.processor, "release", (float) node[ids::releaseMs]);
                }
            }

            if (savedBlob.isNotEmpty() && savedBlob != runtime.stateBlob)
            {
                // Model recall is not an editor gesture. Reattach after the
                // synchronous restore so native Master recalls cannot dirty an
                // otherwise clean document or write spurious automation.
                pluginStateWatchers.erase (key);
                pluginParamWatchers.erase (key);
                runtime.restoreSavedState (savedBlob);
            }

            const bool needsPrepare = ! juce::approximatelyEqual (runtime.sampleRate,
                                                                  hostSampleRate)
                                   || runtime.blockSize != hostBlockSize;
            if (needsPrepare)
            {
                const ScopedProcessingSuspension suspended (*runtime.processor);
                runtime.processor->releaseResources();
                runtime.processor->setPlayConfigDetails (2, 2, hostSampleRate, hostBlockSize);
                runtime.processor->prepareToPlay (hostSampleRate, hostBlockSize);
                runtime.sampleRate = hostSampleRate;
                runtime.blockSize = hostBlockSize;
                runtime.enabled = enabled;
            }
            if (runtime.processor != nullptr && pluginParamWatchers.count (key) == 0)
            {
                attachPluginParamWatchers (key, *runtime.processor);
                pluginStateWatchers[key]
                    = std::make_unique<PluginStateWatcher> (*runtime.processor);
            }
        };

        sync (model.master(), ProjectModel::NativeModule::eq);
        sync (model.master(), ProjectModel::NativeModule::compressor);
        sync (model.master(), ProjectModel::NativeModule::limiter);

        bool removingProcessor = false;
        for (const auto& [key, runtime] : nativeStripProcessors)
            removingProcessor = removingProcessor || wanted.count (key) == 0;
        if (removingProcessor)
            inspector.closeNativeEditor (false);
        for (auto it = nativeStripProcessors.begin(); it != nativeStripProcessors.end();)
            if (wanted.count (it->first) != 0)
                ++it;
            else
            {
                closeNativeModuleWindow (it->first);
                pluginStateWatchers.erase (it->first);
                pluginParamWatchers.erase (it->first);
                lastTouchedPluginParam.erase (it->first);
                it = nativeStripProcessors.erase (it);
            }
    }

    std::shared_ptr<AudioProcessor> MainComponent::nativeStripProcessor (
        const ValueTree& owner, ProjectModel::NativeModule module) const
    {
        const auto found = nativeStripProcessors.find (nativeStripKey (owner, module));
        return found != nativeStripProcessors.end() ? found->second.processor : nullptr;
    }

    void MainComponent::syncPluginInstances()
    {
        // Create instances for new Plugin nodes; drop those whose node went.
        std::set<juce::String> wanted;
        const double nowMilliseconds = Time::getMillisecondCounterHiRes();

        auto recordSandboxFailure = [this, nowMilliseconds] (
            const String& nodeId, const String& pluginName, const String& reason)
        {
            auto& recovery = sandboxRecovery[nodeId];
            const auto action = plugin_sandbox::recordFailure (recovery, nowMilliseconds);
            const auto detail = reason.isNotEmpty() ? ": " + reason : String();
            const auto suffix = action == plugin_sandbox::RecoveryAction::quarantined
                ? "; isolated processing quarantined until the preference or audio device changes"
                : "; using in-process fallback before a bounded automatic retry";
            statusLabel.setText (pluginName + " worker unavailable" + detail + suffix,
                                 dontSendNotification);
        };

        auto processOwner = [&] (juce::ValueTree owner)
        {
            for (const auto node : ProjectModel::getPlugins (owner))
            {
                const auto nodeId = node[ids::id].toString();
                wanted.insert (nodeId);
                if (! instances.count (nodeId))
                {
                    auto desc = PluginHost::descFromXml (node[ids::desc].toString());
                    if (desc == nullptr)
                    {
                        failedPlugins.insert (nodeId);
                        continue;
                    }

                    // A plugin that already failed once won't succeed on the next
                    // model change — don't retry every sync (that's a stall storm),
                    // and tell the user ONCE instead of failing silently.
                    if (failedPlugins.count (nodeId))
                        continue;

                    if (auto instance = pluginHost.createInstance (*desc, hostSampleRate,
                                                                   hostBlockSize))
                    {
                        // Scans cannot tell a MIDI effect from an audio one;
                        // the loaded instance can. Remember it for the browser.
                        pluginHost.rememberMidiTraits (*desc, PluginHost::traitsOf (*instance));

                        // Restore saved state (project load / undo of a remove);
                        // a new insert starts on the program it reports.
                        juce::MemoryBlock blob;
                        if (blob.fromBase64Encoding (node[ids::blob].toString())
                            && blob.getSize() > 0)
                            instance->setStateInformation (blob.getData(), (int) blob.getSize());
                        else
                            PluginHost::startOnReportedProgram (*instance, *desc);

                        instance->setPlayHead (engine.pluginPlayHead());   // tempo sync
                        instances[nodeId] = std::move (instance);
                        failedPlugins.erase (nodeId);
                        attachPluginParamWatchers (nodeId, *instances[nodeId]);
                        std::function<void()> parameterInfoChanged;
                        if (auto* clapSource = dynamic_cast<ClapHostChangeSource*> (
                                instances[nodeId].get()))
                        {
                            Component::SafePointer<MainComponent> safe (this);
                            parameterInfoChanged = [safe, nodeId, clapSource]
                            {
                                if (safe == nullptr
                                    || ! clapSource->isClapParameterTopologyChanging())
                                    return;
                                safe->inspector.closeEmbeddedEditorForNode (nodeId);
                                safe->pluginWindows.erase (nodeId);
                                if (auto found = safe->pluginParamWatchers.find (nodeId);
                                    found != safe->pluginParamWatchers.end())
                                    found->second.clear();
                                MessageManager::callAsync ([safe, nodeId]
                                {
                                    if (safe == nullptr) return;
                                    const auto foundInstance = safe->instances.find (nodeId);
                                    if (foundInstance == safe->instances.end()) return;
                                    auto& watchers = safe->pluginParamWatchers[nodeId];
                                    if (watchers.empty())
                                        safe->attachPluginParamWatchers (
                                            nodeId, *foundInstance->second);
                                });
                            };
                        }
                        pluginStateWatchers[nodeId] = std::make_unique<PluginStateWatcher> (
                            *instances[nodeId], std::move (parameterInfoChanged));
                    }
                    else
                    {
                        failedPlugins.insert (nodeId);
                        statusLabel.setText ("Plugin failed to load: "
                                                 + node[ids::name].toString()
                                                 + " (bypassed - check the Plugin Manager)",
                                             dontSendNotification);
                        continue;
                    }
                }

                // Changing a key or output route changes the processor's bus
                // layout. Do that here, never in the audio callback. Unsupported
                // auxiliaries remain disabled and simply emit no engine route.
                const auto routedOutputBuses = owner.hasType (ids::Track)
                    ? requestedPluginOutputs (model, nodeId) : std::vector<int> {};
                prepareHostedPlugin (*instances[nodeId], hostSampleRate, hostBlockSize,
                                     node[ids::slot].toString() == pluginslot::midifx,
                                     ProjectModel::getPluginSidechain (node).isNotEmpty(),
                                     routedOutputBuses, false);

                // The bounded live rollout covers supported effects,
                // instruments and MIDI-only processors, including routed
                // auxiliary outputs owned by an ordinary track.
                auto& processor = *instances[nodeId];
                const auto tag = node[ids::slot].toString();
                plugin_sandbox::Role role = plugin_sandbox::Role::unsupported;
                if (tag == pluginslot::midifx || processor.isMidiEffect())
                    role = plugin_sandbox::Role::midiEffect;
                else if (tag == pluginslot::instrument
                         || processor.getPluginDescription().isInstrument
                         || (tag.isEmpty() && processor.acceptsMidi()
                             && processor.getTotalNumInputChannels() == 0))
                    role = plugin_sandbox::Role::instrument;
                else if (tag == pluginslot::audiofx || tag.isEmpty())
                    role = plugin_sandbox::Role::audioEffect;
                const auto mainChannels = [&processor] (bool input)
                {
                    if (processor.getBusCount (input) <= 0) return 0;
                    if (const auto* bus = processor.getBus (input, 0))
                        return bus->getNumberOfChannels();
                    return 0;
                };
                const bool eligible = plugin_sandbox::isEligible ({
                    settings.getRuntimePluginSandboxEnabled(),
                    role,
                    ProjectModel::getPluginSidechain (node).isNotEmpty(),
                    ! routedOutputBuses.empty(),
                    processor.getBusCount (true),
                    processor.getBusCount (false),
                    processor.getTotalNumInputChannels(),
                    processor.getTotalNumOutputChannels(),
                    mainChannels (true),
                    mainChannels (false)
                });

                if (! eligible)
                {
                    sandboxRuntimes.erase (nodeId);
                    sandboxRecovery.erase (nodeId);
                    continue;
                }

                const auto runtime = sandboxRuntimes.find (nodeId);
                const bool offline = exporting.load (std::memory_order_acquire);
                const bool current = runtime != sandboxRuntimes.end()
                    && runtime->second.process != nullptr
                    && runtime->second.process->isReady()
                    && juce::approximatelyEqual (runtime->second.sampleRate, hostSampleRate)
                    && runtime->second.blockSize == hostBlockSize
                    && runtime->second.offline == offline
                    && (! offline || runtime->second.offlineGeneration
                                        == offlineSandboxGeneration);
                if (! current && runtime != sandboxRuntimes.end())
                    sandboxRuntimes.erase (runtime);
                if (current)
                    continue;

                if (const auto recovery = sandboxRecovery.find (nodeId);
                    recovery != sandboxRecovery.end()
                    && ! plugin_sandbox::retryIsDue (recovery->second, nowMilliseconds))
                    continue;

                auto description = PluginHost::descFromXml (node[ids::desc].toString());
                if (description == nullptr)
                {
                    recordSandboxFailure (nodeId, node[ids::name].toString(),
                                          "invalid plugin description");
                    continue;
                }
                if (const auto resolved = pluginHost.resolveDescription (*description))
                    *description = *resolved;

                plugin_sandbox::Configuration config;
                config.description = *description;
                config.sampleRate = hostSampleRate;
                config.maximumBlockSize = hostBlockSize;
                config.midiEffectOnly = role == plugin_sandbox::Role::midiEffect;
                config.busesLayout = processor.getBusesLayout();
                processor.getStateInformation (config.state);
                if (const auto watcher = pluginStateWatchers.find (nodeId);
                    watcher != pluginStateWatchers.end())
                {
                    watcher->second->lastFingerprint = plugin_sandbox::fingerprintState (
                        config.state.getData(), config.state.getSize());
                    watcher->second->fingerprintValid = true;
                }

                auto process = std::make_shared<plugin_sandbox::Process>();
                const auto launched = process->start (config);
                if (launched.wasOk())
                {
                    process->setOfflineMode (offline);
                    // Reopening selects the safe generic editor for this newly
                    // isolated node; never leave an already-created custom UI
                    // resident after isolation becomes active.
                    pluginWindows.erase (nodeId);
                    sandboxRuntimes[nodeId] = { std::move (process), hostSampleRate,
                                                hostBlockSize, nowMilliseconds, offline,
                                                offline ? offlineSandboxGeneration : 0 };
                    if (const auto recovery = sandboxRecovery.find (nodeId);
                        recovery != sandboxRecovery.end())
                    {
                        statusLabel.setText (
                            node[ids::name].toString()
                                + " worker restarted; monitoring before clearing its failure count",
                            dontSendNotification);
                    }
                }
                else
                {
                    recordSandboxFailure (nodeId, node[ids::name].toString(),
                                          launched.getErrorMessage());
                }
            }
        };

        for (const auto track : model.tracks())
            processOwner (track);
        processOwner (model.master());

        for (auto it = instances.begin(); it != instances.end();)
        {
            if (! wanted.count (it->first))
            {
                inspector.closeEmbeddedEditorForNode (it->first);
                pluginWindows.erase (it->first);   // editor window first
                pluginStateWatchers.erase (it->first); // detach processor listener
                pluginParamWatchers.erase (it->first); // detach parameter listeners
                lastTouchedPluginParam.erase (it->first);
                it = instances.erase (it);         // snapshots keep it alive till GC
            }
            else
                ++it;
        }

        // Forget failures whose node was removed (a re-add retries cleanly).
        for (auto it = failedPlugins.begin(); it != failedPlugins.end();)
            it = wanted.count (*it) ? std::next (it) : failedPlugins.erase (it);
        for (auto it = sandboxRuntimes.begin(); it != sandboxRuntimes.end();)
            it = wanted.count (it->first) ? std::next (it) : sandboxRuntimes.erase (it);
        for (auto it = sandboxRecovery.begin(); it != sandboxRecovery.end();)
            it = wanted.count (it->first) ? std::next (it) : sandboxRecovery.erase (it);
    }

    void MainComponent::attachPluginParamWatchers (
        const juce::String& nodeId, juce::AudioProcessor& instance)
    {
        auto& watchers = pluginParamWatchers[nodeId];
        watchers.clear();
        const auto& params = instance.getParameters();
        watchers.reserve ((size_t) params.size());
        for (int i = 0; i < params.size(); ++i)
            if (params[i] != nullptr)
                watchers.push_back (
                    std::make_unique<PluginParamWatcher> (nodeId, i, *params[i]));
    }

    void MainComponent::drainPluginParameterAutomation()
    {
        using AM = ProjectModel::AutoMode;
        const bool playing = engine.isPlaying();
        const double t = engine.getPlayheadSeconds();
        const double nowMilliseconds = Time::getMillisecondCounterHiRes();
        bool sandboxFailed = false;
        bool sandboxQuarantined = false;
        String sandboxFailureName;
        String sandboxFailureReason;

        auto laneValueAt = [this, t] (const ValueTree& lane, float fallback)
        {
            if (! lane.isValid() || lane.getNumChildren() == 0)
                return fallback;
            std::vector<automation::Point> points;
            points.reserve ((size_t) lane.getNumChildren());
            for (const auto point : lane)
                points.push_back ({ model.pointTimeSeconds (point), (float) point[ids::value],
                                    (float) point.getProperty (ids::curve, 0.0f) });
            return automation::evaluate (points, t);
        };

        for (auto& [nodeId, watchers] : pluginParamWatchers)
        {
            ProjectModel::NativeModule nativeModule = ProjectModel::NativeModule::eq;
            const auto nativeOwner = nativeStripOwnerForKey (model, nodeId, nativeModule);
            if (nativeOwner.isValid())
            {
                const auto mode = ProjectModel::getTrackAutoMode (nativeOwner);
                for (auto& watcher : watchers)
                {
                    const bool touched = watcher->touchedSincePoll.exchange (
                        false, std::memory_order_acq_rel);
                    const bool gestureNow
                        = watcher->gestureActive.load (std::memory_order_acquire);
                    if (touched)
                        setDirty (true);
                    if (! gestureNow && ! touched)
                        watcher->writingGesture = false;

                    if (! playing || mode != AM::latch)
                        watcher->latched = false;
                    else if (touched)
                        watcher->latched = true;

                    auto* identified = dynamic_cast<AudioProcessorParameterWithID*> (
                        watcher->parameter);
                    if (identified == nullptr)
                        continue;
                    const auto ref = ProjectModel::nativeParamRef (
                        nativeModule, identified->paramID);
                    const auto baseLane = ProjectModel::getLane (nativeOwner, ref);

                    bool shouldWrite = false;
                    if (mode == AM::touch)      shouldWrite = playing && touched;
                    else if (mode == AM::latch) shouldWrite = playing && watcher->latched;
                    else if (mode == AM::write) shouldWrite = playing
                        && (touched || baseLane.isValid());
                    else if (mode == AM::trim)  shouldWrite = touched;
                    if (! shouldWrite)
                        continue;

                    if (touched && ! watcher->writingGesture)
                    {
                        model.undo.beginNewTransaction (
                            mode == AM::trim ? "Trim native automation"
                                             : "Write native automation");
                        watcher->writingGesture = true;
                    }

                    const float desired = (touched || mode == AM::latch)
                        ? watcher->latest.load (std::memory_order_relaxed)
                        : (watcher->parameter != nullptr ? watcher->parameter->getValue()
                                                         : watcher->latest.load());
                    if (mode == AM::trim)
                    {
                        auto trimLane = model.getOrCreateLane (
                            nativeOwner, ProjectModel::trimParamRef (ref));
                        float base = 0.0f;
                        if (baseLane.isValid() && baseLane.getNumChildren() > 0)
                            base = laneValueAt (baseLane, desired);
                        else if (trimLane.hasProperty (ids::baseValue))
                            base = (float) trimLane[ids::baseValue];
                        else
                        {
                            base = watcher->gestureStart.load (std::memory_order_relaxed);
                            trimLane.setProperty (ids::baseValue, base, &model.undo);
                        }
                        model.writeAutomationPoint (
                            trimLane, t, jlimit (-1.0f, 1.0f, desired - base));
                    }
                    else
                    {
                        auto lane = model.getOrCreateLane (nativeOwner, ref);
                        if (! lane.hasProperty (ids::baseValue))
                            lane.setProperty (
                                ids::baseValue,
                                watcher->gestureStart.load (std::memory_order_relaxed),
                                &model.undo);
                        const auto trimLane = ProjectModel::getLane (
                            nativeOwner, ProjectModel::trimParamRef (ref));
                        const float trim = laneValueAt (trimLane, 0.0f);
                        model.writeAutomationPoint (
                            lane, t, jlimit (0.0f, 1.0f, desired - trim));
                    }
                }
                continue;
            }

            auto node = model.getPluginNodeById (nodeId);
            auto track = node.isValid() ? node.getParent().getParent() : ValueTree();
            const auto stateWatcher = pluginStateWatchers.find (nodeId);
            bool stateChanged = stateWatcher != pluginStateWatchers.end()
                && stateWatcher->second->hasStateChange();
            if (stateChanged && ! projectDirty)
                setDirty (true);

            std::shared_ptr<plugin_sandbox::Process> sandbox;
            if (auto runtime = sandboxRuntimes.find (nodeId);
                runtime != sandboxRuntimes.end())
            {
                sandbox = runtime->second.process;
                const bool stateRejected = sandbox != nullptr
                    && sandbox->didLastStateUpdateFail();
                if (sandbox != nullptr
                    && (sandbox->poll() == plugin_sandbox::Process::State::failed
                        || stateRejected))
                {
                    sandboxFailed = true;
                    sandboxFailureName = node.getProperty (ids::name, "Plugin").toString();
                    sandboxFailureReason = stateRejected
                        ? "worker rejected an opaque state update" : sandbox->getLastError();
                    sandboxQuarantined = sandboxQuarantined
                        || plugin_sandbox::recordFailure (
                               sandboxRecovery[nodeId], nowMilliseconds)
                               == plugin_sandbox::RecoveryAction::quarantined;
                    sandboxRuntimes.erase (runtime);
                    sandbox.reset();
                }
                else if (sandbox != nullptr)
                {
                    if (const auto recovery = sandboxRecovery.find (nodeId);
                        recovery != sandboxRecovery.end())
                    {
                        if (plugin_sandbox::hasBeenStableLongEnough (
                                runtime->second.readySinceMilliseconds, nowMilliseconds))
                            sandboxRecovery.erase (recovery);
                    }

                    // A custom editor hosted by the worker may change opaque
                    // state without touching a parameter (for example its own
                    // preset browser). The worker publishes one atomic sidecar
                    // at a time while stopped; apply it to the authoritative
                    // control instance so project save/relaunch is exact, then
                    // acknowledge it instead of echoing it back to the worker.
                    if (stateWatcher != pluginStateWatchers.end())
                    {
                        MemoryBlock remoteEditorState;
                        if (sandbox->consumeNativeEditorState (remoteEditorState))
                        {
                            for (auto& watcher : watchers)
                                watcher->applyingSandboxValue.store (
                                    true, std::memory_order_release);
                            stateWatcher->second->processor->setStateInformation (
                                remoteEditorState.getData(),
                                (int) remoteEditorState.getSize());
                            for (auto& watcher : watchers)
                                watcher->applyingSandboxValue.store (
                                    false, std::memory_order_release);
                            stateWatcher->second->lastFingerprint =
                                plugin_sandbox::fingerprintState (
                                    remoteEditorState.getData(),
                                    remoteEditorState.getSize());
                            stateWatcher->second->fingerprintValid = true;
                            stateWatcher->second->dirty.store (false,
                                                               std::memory_order_release);
                            stateChanged = false;
                            setDirty (true);
                        }
                    }

                    // Compatibility fallback for plugins that never emit
                    // nonParameterStateChanged. Poll only a visible, stopped,
                    // idle editor and at most once per second; normal playback
                    // and active gestures never pay for opaque serialization.
                    if (stateWatcher != pluginStateWatchers.end()
                        && ! stateChanged
                        && ! playing
                        && pluginWindows.count (nodeId) != 0
                        && ! sandbox->isStateUpdatePending()
                        && nowMilliseconds
                               - stateWatcher->second->lastFallbackPollMilliseconds >= 1000.0)
                    {
                        bool gestureActive = false;
                        for (const auto& watcher : watchers)
                            gestureActive = gestureActive
                                || watcher->gestureActive.load (std::memory_order_acquire)
                                || watcher->sandboxGestureActive;

                        if (! gestureActive)
                        {
                            MemoryBlock observed;
                            stateWatcher->second->processor->getStateInformation (observed);
                            const auto fingerprint = plugin_sandbox::fingerprintState (
                                observed.getData(), observed.getSize());
                            stateWatcher->second->lastFallbackPollMilliseconds = nowMilliseconds;
                            if (stateWatcher->second->fingerprintValid
                                && fingerprint != stateWatcher->second->lastFingerprint)
                            {
                                stateWatcher->second->dirty.store (true,
                                                                   std::memory_order_release);
                                stateChanged = true;
                                if (! projectDirty) setDirty (true);
                            }
                            else
                            {
                                stateWatcher->second->lastFingerprint = fingerprint;
                                stateWatcher->second->fingerprintValid = true;
                            }
                        }
                    }

                    if (stateWatcher != pluginStateWatchers.end()
                        && stateChanged
                        && ! sandbox->isStateUpdatePending())
                    {
                        MemoryBlock state;
                        stateWatcher->second->processor->getStateInformation (state);
                        const auto published = sandbox->setStateInformation (state);
                        if (published.wasOk())
                        {
                            stateWatcher->second->lastFingerprint =
                                plugin_sandbox::fingerprintState (
                                    state.getData(), state.getSize());
                            stateWatcher->second->fingerprintValid = true;
                            stateWatcher->second->dirty.store (false,
                                                               std::memory_order_release);
                            setDirty (true);
                        }
                        else
                        {
                            sandboxFailed = true;
                            sandboxFailureName = node.getProperty (ids::name, "Plugin").toString();
                            sandboxFailureReason = published.getErrorMessage();
                            sandboxQuarantined = sandboxQuarantined
                                || plugin_sandbox::recordFailure (
                                       sandboxRecovery[nodeId], nowMilliseconds)
                                       == plugin_sandbox::RecoveryAction::quarantined;
                            sandboxRuntimes.erase (runtime);
                            sandbox.reset();
                        }
                    }
                }
            }

            // A missing/recovering worker will be launched from this control
            // instance's current state, so no separate update remains pending.
            if (sandbox == nullptr && stateWatcher != pluginStateWatchers.end() && stateChanged)
                stateWatcher->second->captureBaseline();

            auto syncSandboxParameter = [this, &sandbox] (PluginParamWatcher& watcher,
                                                           bool touched)
            {
                if (sandbox == nullptr || watcher.parameter == nullptr)
                    return false;

                const auto begin = sandbox->getEditorGestureBeginSequence (
                    watcher.paramIndex);
                const auto end = sandbox->getEditorGestureEndSequence (
                    watcher.paramIndex);
                const bool gestureEvent = begin != watcher.sandboxGestureBeginSequence
                    || end != watcher.sandboxGestureEndSequence;
                watcher.sandboxGestureBeginSequence = begin;
                watcher.sandboxGestureEndSequence = end;
                watcher.sandboxGestureActive = begin > end;

                if (touched)
                {
                    sandbox->setParameterValue (
                        watcher.paramIndex,
                        watcher.latest.load (std::memory_order_relaxed));
                    return false;
                }

                const auto revision = sandbox->getParameterRevision (watcher.paramIndex);
                const bool remoteValueChanged = revision != 0
                    && revision != watcher.sandboxParameterRevision;
                watcher.sandboxParameterRevision = revision;
                if (remoteValueChanged)
                {
                    if (const auto mirrored = sandbox->getParameterValue (watcher.paramIndex))
                    {
                        watcher.applyingSandboxValue.store (true, std::memory_order_release);
                        watcher.parameter->setValue (*mirrored);
                        watcher.applyingSandboxValue.store (false, std::memory_order_release);
                        setDirty (true);
                    }
                }
                return remoteValueChanged
                    && (gestureEvent || watcher.sandboxGestureActive);
            };

            if (! track.hasType (ids::Track))
            {
                // Master plugins have no per-track automation mode, but their
                // last-touched parameter is still a valid MIDI-learn target.
                for (auto& watcher : watchers)
                {
                    bool touched = watcher->touchedSincePoll.exchange (
                        false, std::memory_order_acq_rel);
                    touched = syncSandboxParameter (*watcher, touched) || touched;
                    if (touched)
                    {
                        lastTouchedPluginParam[nodeId] = watcher->paramIndex;
                        setDirty (true);
                    }
                }
                continue;
            }

            const auto mode = ProjectModel::getTrackAutoMode (track);
            for (auto& watcher : watchers)
            {
                bool touched =
                    watcher->touchedSincePoll.exchange (false, std::memory_order_acq_rel);
                touched = syncSandboxParameter (*watcher, touched) || touched;
                const bool gestureNow =
                    watcher->gestureActive.load (std::memory_order_acquire)
                    || watcher->sandboxGestureActive;

                if (touched)
                {
                    lastTouchedPluginParam[nodeId] = watcher->paramIndex;
                    setDirty (true);
                }

                if (! gestureNow && ! touched)
                    watcher->writingGesture = false;

                if (! playing || mode != AM::latch)
                    watcher->latched = false;
                else if (touched)
                    watcher->latched = true;

                const auto ref = "pl_" + nodeId + "_" + String (watcher->paramIndex);
                const auto baseLane = ProjectModel::getLane (track, ref);

                bool shouldWrite = false;
                if (mode == AM::touch)      shouldWrite = playing && touched;
                else if (mode == AM::latch) shouldWrite = playing && watcher->latched;
                else if (mode == AM::write) shouldWrite = playing
                    && (touched || baseLane.isValid());
                else if (mode == AM::trim)  shouldWrite = touched;

                if (! shouldWrite)
                    continue;

                if (touched && ! watcher->writingGesture)
                {
                    model.undo.beginNewTransaction (
                        mode == AM::trim ? "Trim plugin automation"
                                         : "Write plugin automation");
                    watcher->writingGesture = true;
                }

                const float desired = (touched || mode == AM::latch)
                    ? watcher->latest.load (std::memory_order_relaxed)
                    : (watcher->parameter != nullptr ? watcher->parameter->getValue()
                                                     : watcher->latest.load());

                if (mode == AM::trim)
                {
                    auto trimLane = model.getOrCreateLane (
                        track, ProjectModel::trimParamRef (ref));
                    float base = 0.0f;
                    if (baseLane.isValid() && baseLane.getNumChildren() > 0)
                    {
                        base = laneValueAt (baseLane, desired);
                    }
                    else if (trimLane.hasProperty (ids::baseValue))
                    {
                        base = (float) trimLane[ids::baseValue];
                    }
                    else
                    {
                        base = watcher->gestureStart.load (std::memory_order_relaxed);
                        trimLane.setProperty (ids::baseValue, base, &model.undo);
                    }
                    model.writeAutomationPoint (
                        trimLane, t, juce::jlimit (-1.0f, 1.0f, desired - base));
                }
                else
                {
                    auto lane = model.getOrCreateLane (track, ref);
                    if (! lane.hasProperty (ids::baseValue))
                        lane.setProperty (
                            ids::baseValue,
                            watcher->gestureStart.load (std::memory_order_relaxed),
                            &model.undo);
                    const auto trimLane = ProjectModel::getLane (
                        track, ProjectModel::trimParamRef (ref));
                    const float trim = laneValueAt (trimLane, 0.0f);
                    model.writeAutomationPoint (lane, t,
                        juce::jlimit (0.0f, 1.0f, desired - trim));
                }
            }
        }

        if (sandboxFailed)
        {
            const auto detail = sandboxFailureReason.isNotEmpty()
                ? ": " + sandboxFailureReason : String();
            const auto recoveryText = sandboxQuarantined
                ? "; isolated processing quarantined after repeated failures"
                : "; using in-process fallback before a bounded automatic retry";
            statusLabel.setText (
                sandboxFailureName + " worker stopped" + detail
                    + recoveryText,
                dontSendNotification);
            rebuildEngineState();
        }
        else
        {
            // A retry is initiated only by this 30 Hz control timer. Unrelated
            // model edits therefore cannot defeat the backoff deadline.
            for (const auto& [nodeId, recovery] : sandboxRecovery)
                if (sandboxRuntimes.count (nodeId) == 0
                    && plugin_sandbox::retryIsDue (recovery, nowMilliseconds))
                {
                    rebuildEngineState();
                    break;
                }
        }
    }

    void MainComponent::settleNewPluginPlacement (ValueTree node)
    {
        // Normally the next message-loop pass loads new inserts; do it now.
        handleUpdateNowIfNeeded();
        const auto found = instances.find (node[ids::id].toString());
        if (! node.isValid() || found == instances.end() || found->second == nullptr)
            return;   // it failed to load; the chain shows that as usual

        auto owner = node.getParent().getParent();
        const bool onMidiTrack = owner.hasType (ids::Track)
                              && owner[ids::kind].toString() == "midi";
        const auto traits = PluginHost::traitsOf (*found->second);
        const auto slot = node[ids::slot].toString();
        const auto settled = plugin_roles::settledSlot (slot, traits, onMidiTrack);
        const auto name = node[ids::name].toString();
        if (settled == slot)
        {
            if (slot == pluginslot::audiofx && plugin_roles::isMidiProcessor (traits))
                statusLabel.setText (name + " is a MIDI effect; it only changes notes on a MIDI track.",
                                     dontSendNotification);
            return;
        }

        // An instance is prepared for its slot when it is created, so move it
        // by re-inserting rather than re-tagging. Still the same undo step.
        const auto description = node[ids::desc].toString();
        model.removePlugin (node);
        model.addPlugin (owner, description, name, settled);
        handleUpdateNowIfNeeded();
        statusLabel.setText (settled == pluginslot::midifx
                                 ? name + " takes and sends MIDI, so it was placed before the instrument."
                                 : name + " takes no MIDI, so it was placed with the audio effects.",
                             dontSendNotification);
    }

    void MainComponent::capturePluginStates()
    {
        auto capture = [this] (juce::ValueTree owner)
        {
            for (auto node : ProjectModel::getPlugins (owner))
                if (auto it = instances.find (node[ids::id].toString());
                    it != instances.end())
                {
                    juce::MemoryBlock blob;
                    it->second->getStateInformation (blob);
                    // A plug-in that could not produce its state right now (a
                    // CLAP save that timed out waiting for quiescence returns
                    // an empty blob) must not erase the state we already hold;
                    // the next capture will try again.
                    if (blob.isEmpty() && node[ids::blob].toString().isNotEmpty())
                        continue;
                    model.setPluginStateBlob (node, blob.toBase64Encoding());
                    if (const auto watcher = pluginStateWatchers.find (node[ids::id].toString());
                        watcher != pluginStateWatchers.end())
                        watcher->second->rememberState (blob);
                }
        };
        for (const auto track : model.tracks())
            capture (track);
        capture (model.master());

        auto captureNative = [this] (ValueTree owner, ProjectModel::NativeModule module)
        {
            const auto node = ProjectModel::getNativeModule (owner, module);
            const auto key = nativeStripKey (owner, module);
            auto found = nativeStripProcessors.find (key);
            if (! node.isValid() || found == nativeStripProcessors.end()
                || found->second.processor == nullptr)
                return;
            MemoryBlock blob;
            found->second.processor->getStateInformation (blob);
            found->second.stateBlob = blob.toBase64Encoding();
            model.setPluginStateBlob (node, found->second.stateBlob);
        };
        captureNative (model.master(), ProjectModel::NativeModule::eq);
        captureNative (model.master(), ProjectModel::NativeModule::compressor);
        captureNative (model.master(), ProjectModel::NativeModule::limiter);
    }

    std::vector<ValueTree> MainComponent::missingPluginNodes() const
    {
        std::vector<ValueTree> missing;
        auto collect = [this, &missing] (ValueTree owner)
        {
            for (const auto node : ProjectModel::getPlugins (owner))
                if (instances.find (node[ids::id].toString()) == instances.end())
                    missing.push_back (node);
        };
        for (const auto track : model.tracks())
            collect (track);
        collect (model.master());
        return missing;
    }

    bool MainComponent::retryMissingPlugin (const String& nodeId)
    {
        failedPlugins.erase (nodeId);
        rebuildEngineState();
        const bool recovered = instances.find (nodeId) != instances.end();
        const auto node = model.getPluginNodeById (nodeId);
        statusLabel.setText (recovered
            ? "Recovered plugin: " + node[ids::name].toString() + " (saved state restored)."
            : "Still unavailable: " + node[ids::name].toString()
                + ". Install/allow it, rescan, then retry.",
            dontSendNotification);
        return recovered;
    }

    int MainComponent::retryAllMissingPlugins()
    {
        const int before = static_cast<int> (missingPluginNodes().size());
        if (before == 0)
            return 0;
        failedPlugins.clear();
        rebuildEngineState();
        const int remaining = static_cast<int> (missingPluginNodes().size());
        const int recovered = before - remaining;
        statusLabel.setText (remaining == 0
            ? "Recovered all " + String (recovered) + " missing plugin"
                + (recovered == 1 ? "." : "s.")
            : "Recovered " + String (recovered) + "; " + String (remaining)
                + (remaining == 1 ? " plugin is" : " plugins are") + " still unavailable.",
            dontSendNotification);
        return recovered;
    }

    void MainComponent::warnAboutMissingPlugins()
    {
        const auto missing = missingPluginNodes();
        if (missing.empty())
            return;

        String message = String (missing.size())
            + (missing.size() == 1 ? " plugin could not be loaded:\n\n"
                                   : " plugins could not be loaded:\n\n");
        const int shown = jmin (8, static_cast<int> (missing.size()));
        for (int i = 0; i < shown; ++i)
        {
            const auto& node = missing[static_cast<size_t> (i)];
            message << juce::String::fromUTF8 ("• ") << node[ids::name].toString();
            if (const auto desc = PluginHost::descFromXml (node[ids::desc].toString()))
                message << " (" << desc->pluginFormatName << ")";
            message << "\n";
        }
        if (static_cast<int> (missing.size()) > shown)
            message << "...and " << String (static_cast<int> (missing.size()) - shown)
                    << " more.\n";
        message << "\nTheir chain positions, routing, identity, and opaque state are preserved. "
                   "They are bypassed until the exact plugins are available; saving will not "
                   "discard their state.";

        auto window = std::make_shared<AlertWindow> (
            "Missing plugins", message, MessageBoxIconType::WarningIcon);
        window->addButton ("Retry now", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Plugin Manager", 2);
        window->addButton ("Continue", 0, KeyPress (KeyPress::escapeKey));
        Component::SafePointer<MainComponent> safe (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window] (int result)
            {
                if (safe == nullptr) return;
                if (result == 1) safe->retryAllMissingPlugins();
                else if (result == 2) safe->openPluginManager();
            }), false);
    }

    void MainComponent::scheduleMissingPluginCheck()
    {
        Component::SafePointer<MainComponent> safe (this);
        Timer::callAfterDelay (150, [safe]
        {
            if (safe == nullptr) return;
            if (Component::getCurrentlyModalComponent() != nullptr)
            {
                safe->scheduleMissingPluginCheck();
                return;
            }
            safe->rebuildEngineState();
            safe->warnAboutMissingPlugins();
        });
    }

    // Add a centred in-app floating window owning `content` (sized from the
    // content, or a fallback). Returns it so callers can wire panel callbacks
    // that need to close the window (call its onClose).
    FloatingWindow* MainComponent::showFloating (const juce::String& title,
                                                 std::unique_ptr<Component> content)
    {
        if (content->getWidth() <= 0 || content->getHeight() <= 0)
            content->setSize (520, 420);

        // Open centred in the workspace, below the transport and the shell row.
        // Centred over the whole window, a tall panel's top edge cut through
        // Arrange / Mix / Edit. The title bar and close control stay reachable
        // at the minimum app size: scrollable panels adapt to the smaller
        // content area, and wide editors use the full width.
        const juce::Point<int> preferredSize { content->getWidth(),
                                               content->getHeight() + FloatingWindow::kTitleH };
        auto win = std::make_unique<FloatingWindow> (title, std::move (content));
        win->setBounds (placeFloatingPanel (preferredSize, floatingArea()));
        auto* raw = win.get();
        raw->onClose = [this, raw] { closeFloating (raw); };
        addAndMakeVisible (*win);
        win->toFront (true);

        // Fade the dialog in (150ms) instead of popping at full opacity.
        raw->setAlpha (0.0f);
        juce::Desktop::getInstance().getAnimator()
            .animateComponent (raw, raw->getBounds(), 1.0f, 150, false, 1.0, 1.0);

        floatingWindows.push_back (std::move (win));
        return raw;
    }

    void MainComponent::launchChooser (int chooserFlags,
                                       std::function<void (const juce::FileChooser&)> callback)
    {
        jassert (chooser != nullptr);
        openChooser = chooser.get();
        chooser->launchAsync (chooserFlags,
            [safe = Component::SafePointer<MainComponent> (this),
             callback = std::move (callback)] (const juce::FileChooser& fc)
            {
                if (safe != nullptr && safe->openChooser == &fc)
                    safe->openChooser = nullptr;
                callback (fc);
            });
    }

    void MainComponent::closeFloating (FloatingWindow* w)
    {
        floatingWindows.erase (std::remove_if (floatingWindows.begin(), floatingWindows.end(),
                                   [w] (auto& p) { return p.get() == w; }),
                               floatingWindows.end());
    }

    void MainComponent::openModulationDialog (juce::ValueTree track)
    {
        auto panel = std::make_unique<ModulatorsPanel> (model, track,
            [this] (juce::String nodeId) -> juce::AudioPluginInstance*
            {
                auto it = instances.find (nodeId);
                return it != instances.end() ? it->second.get() : nullptr;
            });
        panel->onMidiLearnMacro = [this] (juce::String modulatorId)
        { requestMidiLearn ("macro", modulatorId); };
        panel->onOpenMidiMappings = [this] { openMidiMappings(); };
        showFloating (track[ids::name].toString() + juce::String::fromUTF8 (" \xE2\x80\x94 Modulation"),
                      std::move (panel));
    }

    void MainComponent::openHardwareInsertDialog (juce::ValueTree track)
    {
        if (! track.isValid())
            return;
        const auto kind = track[ids::kind].toString();
        if (kind == "vca" || kind == "folder")
            return;

        std::vector<HardwareInsertPanel::ChannelChoice> stereoOuts, monoOuts, stereoIns, monoIns;
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            const auto outNames  = device->getOutputChannelNames();
            const auto activeOut = device->getActiveOutputChannels();
            const auto inNames   = device->getInputChannelNames();
            const auto activeIn  = device->getActiveInputChannels();
            const int monOff = monitorOutputOffset.load (std::memory_order_relaxed);
            const int cueOff = cueOutputOffset.load (std::memory_order_relaxed);

            auto reservedTag = [&] (int compactFirst, int width) -> juce::String
            {
                for (int c = 0; c < width; ++c)
                {
                    const int ch = compactFirst + c;
                    if (ch >= monOff && ch < monOff + 2) return " (Monitor)";
                    if (cueOff >= 0 && ch >= cueOff && ch < cueOff + 2) return " (Cue)";
                }
                return {};
            };

            for (int p = 0; p < outNames.size(); ++p)
            {
                if (! activeOut[p]) continue;
                const int compact = outputrouting::compactChannelOffset (activeOut, p);
                if (compact < 0) continue;
                const auto tag = reservedTag (compact, 1);
                monoOuts.push_back ({
                    p, compact, 1,
                    "Out " + juce::String (p + 1)
                        + (outNames[p].isNotEmpty() ? " - " + outNames[p] : juce::String()) + tag,
                    tag.isNotEmpty()
                });
                if ((p & 1) == 0 && p + 1 < outNames.size() && activeOut[p + 1])
                {
                    const int pairCompact = outputrouting::compactPairOffset (activeOut, p);
                    if (pairCompact >= 0)
                    {
                        const auto pTag = reservedTag (pairCompact, 2);
                        stereoOuts.push_back ({
                            p, pairCompact, 2,
                            "Outs " + juce::String (p + 1) + "/" + juce::String (p + 2)
                                + " - " + outNames[p] + " / " + outNames[p + 1] + pTag,
                            pTag.isNotEmpty()
                        });
                    }
                }
            }

            for (int p = 0; p < inNames.size(); ++p)
            {
                if (! activeIn[p]) continue;
                const int compact = outputrouting::compactChannelOffset (activeIn, p);
                if (compact < 0 || compact >= PlaybackEngine::maxHardwareChannels) continue;
                monoIns.push_back ({
                    p, compact, 1,
                    "In " + juce::String (p + 1)
                        + (inNames[p].isNotEmpty() ? " - " + inNames[p] : juce::String()),
                    false
                });
                if ((p & 1) == 0 && p + 1 < inNames.size() && activeIn[p + 1])
                {
                    const int pairCompact = outputrouting::compactPairOffset (activeIn, p);
                    if (pairCompact >= 0 && pairCompact + 1 < PlaybackEngine::maxHardwareChannels)
                    {
                        stereoIns.push_back ({
                            p, pairCompact, 2,
                            "Ins " + juce::String (p + 1) + "/" + juce::String (p + 2)
                                + " - " + inNames[p] + " / " + inNames[p + 1],
                            false
                        });
                    }
                }
            }
        }

        auto panel = std::make_unique<HardwareInsertPanel> (
            model, engine, track,
            std::move (stereoOuts), std::move (monoOuts),
            std::move (stereoIns), std::move (monoIns),
            hostSampleRate);
        showFloating (track[ids::name].toString() + juce::String::fromUTF8 (" \xE2\x80\x94 Hardware I/O"),
                      std::move (panel));
    }

    void MainComponent::openMidiMappings()
    {
        auto targetName = [this] (juce::ValueTree mapping)
        {
            const auto type = mapping[ids::targetType].toString();
            const auto targetId = mapping[ids::targetId].toString();
            if (type == "macro")
                for (const auto track : model.tracks())
                    for (const auto mod : ProjectModel::getModulators (track))
                        if (mod[ids::id].toString() == targetId)
                            return track[ids::name].toString() + ": "
                                 + mod[ids::name].toString() + " macro";

            if (type == "plugin")
            {
                const int parameter = (int) mapping.getProperty (ids::targetParam, -1);
                const auto node = model.getPluginNodeById (targetId);
                juce::String pluginName = node.isValid() ? node[ids::name].toString()
                                                         : "Missing plugin";
                juce::String parameterName = "parameter " + juce::String (parameter + 1);
                if (auto found = instances.find (targetId); found != instances.end())
                {
                    const auto& parameters = found->second->getParameters();
                    if (parameter >= 0 && parameter < parameters.size()
                        && parameters[parameter] != nullptr)
                        parameterName = parameters[parameter]->getName (36);
                }
                return pluginName + ": " + parameterName;
            }
            if (type == "command")
                return "Command: " + control_surface::commandName (
                    control_surface::commandFromId (targetId));
            return juce::String ("Missing mapping target");
        };
        auto panel = std::make_unique<MidiMappingsPanel> (model, std::move (targetName));
        panel->onLearnCommand = [this] (juce::String commandId)
        { requestMidiLearn ("command", commandId); };
        panel->onConfigureSurface = [this] { configureControlSurface(); };
        showFloating ("Control surfaces & MIDI mappings", std::move (panel));
    }

    void MainComponent::openAudioClipEditor (juce::ValueTree audioClip)
    {
        auto panel = std::make_unique<ClipEditor> (
            model, samples, audioClip,
            [this] (const String& sourceId, const File& file, const String& title)
            { return loadSampleWithProgress (sourceId, file, title); });
        // Audition (Play button / spacebar / noise-reduction preview) plays
        // through the engine's preview voice — the browser-audition path.
        panel->onAudition     = [this] (std::shared_ptr<const LoadedSample> s)
                                { engine.startPreview (std::move (s)); };
        panel->onStopAudition = [this] { engine.stopPreview(); };
        panel->onStatus = [this] (const String& message)
        {
            statusLabel.setText (message, dontSendNotification);
            rebuildEngineState();
        };
        panel->onOpenExternal = [this, audioClip]() mutable { sendClipToAudioEditor (audioClip); };
        panel->onOpenVocalPitch = [this, audioClip]() mutable
        {
            openVocalPitchEditor (audioClip);
        };
        panel->onSendToSampler = [this, audioClip] (std::vector<double> boundaries) mutable
        {
            sendClipSlicesToSampler (audioClip, std::move (boundaries));
        };
        panel->onChopToSamples = [this, audioClip]() mutable { openSliceEditorForClip (audioClip); };
        panel->onExtractGroove = [this, audioClip] (std::vector<double> transientTimes,
                                                    double stepBeats) mutable
        {
            saveClipGrooveTemplate (audioClip, std::move (transientTimes), stepBeats);
        };
        showFloating (juce::String::fromUTF8 ("Audio clip — ") + audioClip[ids::name].toString(), std::move (panel));
    }

    void MainComponent::openVocalPitchEditor (juce::ValueTree audioClip)
    {
        static_assert (vocal_editor_lifecycle::productionRegistrationEnabled);
        if (! audioClip.hasType (ids::Clip) || ! audioClip.isAChildOf (model.state))
        {
            statusLabel.setText ("Vocal editing requires an attached audio clip.",
                                 dontSendNotification);
            return;
        }

        auto source = model.getSourceById (audioClip[ids::contentRef].toString());
        if (! source.hasType (ids::Source)
            || source[ids::type].toString() != "audio")
        {
            statusLabel.setText ("Vocal editing requires a matching audio source.",
                                 dontSendNotification);
            return;
        }

        if (warpPlanForClip (audioClip, source).needsWarp
            || model.clipLoopLengthSeconds (audioClip) > 0.0)
        {
            statusLabel.setText (
                "Consolidate warped, stretched, or looped clips before vocal editing.",
                dontSendNotification);
            return;
        }

        const auto captured = clip_audio_edit::capture (model, audioClip);
        vocal_preparation::Request request { captured.file, captured.modified, captured.fileBytes,
            captured.source.getChildWithName (ids::VocalAnalysis) };
        auto preparation = std::make_unique<VocalWorkPanel<vocal_preparation::Result>> (
            "Preparing vocal audio...", [request] (vocal_background::Context& context)
            { return vocal_preparation::load (request, context); });
        auto* preparing = preparation.get();
        auto* window = showFloating ("Open vocal editor", std::move (preparation));
        preparing->onComplete = [safe = Component::SafePointer<MainComponent> (this),
                                loading = Component::SafePointer<FloatingWindow> (window),
                                audioClip, source, captured] (auto result, String error) mutable
        {
            if (safe == nullptr) return;
            if (loading != nullptr) safe->closeFloating (loading.getComponent());
            if (error.isNotEmpty() || result == nullptr || result->source == nullptr)
            {
                safe->statusLabel.setText (error.isNotEmpty() ? error
                    : result != nullptr && result->error.isNotEmpty() ? result->error
                        : "Vocal preparation cancelled.", dontSendNotification);
                return;
            }
            if (! clip_audio_edit::canCommit (safe->model, audioClip, captured))
            {
                safe->statusLabel.setText ("The clip, project or source changed while opening. Reopen the vocal editor.",
                                           dontSendNotification);
                return;
            }
            const auto prepared = result->source;
            const double sourceStart = captured.offset;
            const double duration = prepared->audio().getNumSamples() / prepared->rate();
            const double available = duration - sourceStart;
            const auto& warp = captured.warp;
            const double sourceLength = juce::jmin (available, warp.sourceSpanSeconds);
            if (! std::isfinite (sourceStart) || ! std::isfinite (sourceLength)
                || sourceStart < 0.0 || sourceLength <= 0.0
                || sourceStart + sourceLength > duration + 1.0e-6)
            {
                safe->statusLabel.setText ("The clip has no valid source window for vocal editing.",
                                     dontSendNotification);
                return;
            }

            vocal_editor_lifecycle::Configuration configuration;
            configuration.sourceStartSeconds = sourceStart;
            configuration.sourceLengthSeconds = sourceLength;
            configuration.viewport = {
                0.0, sourceLength, 24.0f, 108.0f, 960.0, 520.0
            };
            configuration.workflowOptions.commands = {
                sourceLength, vocal_project::PitchSnapMode::chromatic, 0, 0
            };
            configuration.workflowOptions.viewport = {
                0.0, sourceLength, 0.0f, 127.0f,
                juce::jmin (0.05, sourceLength), 6.0f
            };

            auto panel = std::make_unique<VocalPitchEditorComponent> (
                safe->model, source, audioClip, prepared, configuration);
            auto* panelToFocus = panel.get();
            panel->onAudition = [safe] (AudioBuffer<float> audio, double sampleRate)
            {
                if (safe == nullptr) return;
                auto preview = std::make_shared<LoadedSample>();
                preview->buffer = std::move (audio);
                preview->sampleRate = sampleRate;
                preview->lengthSeconds = preview->buffer.getNumSamples() / sampleRate;
                safe->engine.startPreview (std::move (preview));
            };
            panel->onStopAudition = [safe] { if (safe != nullptr) safe->engine.stopPreview(); };
            panel->onStatus = [safe] (const String& message)
            {
                if (safe != nullptr) safe->statusLabel.setText (message, dontSendNotification);
            };
            panel->onProjectChanged = [safe] { if (safe != nullptr) safe->rebuildEngineState(); };
            panel->onSave = [safe]
            {
                if (safe != nullptr) safe->saveProject();
            };
            panel->sourceStillCurrent = [file = captured.file, bytes = captured.fileBytes,
                                         modified = captured.modified]
            {
                return file.existsAsFile() && file.getSize() == bytes && file.getLastModificationTime() == modified;
            };
            safe->showFloating (juce::String::fromUTF8 ("Vocal pitch — ") + audioClip[ids::name].toString(),
                          std::move (panel));
            panelToFocus->grabKeyboardFocus();
        };
        statusLabel.setText ("Preparing vocal audio in the background...", dontSendNotification);
    }

    bool MainComponent::prepareVocalRendersForExport()
    {
        if (vocalRenderCache.suspended || exporting.load() || engine.isRecording()
            || engine.isRealtimeBounceCapturing())
        {
            statusLabel.setText ("Finish the active recording or export before preparing another render.", dontSendNotification);
            return false;
        }
        const ScopedValueSetter<bool> pause (vocalRenderCache.suspended, true);
        vocalRenderCache.synchronise (model);
        if (vocalRenderCache.ready()) return true;
        const auto capturedProject = model.state;
        const auto requests = vocalRenderCache.pendingForExport();
        VocalExportPreparation job (requests);
        const bool completed = job.runThread();
        const auto workerError = job.work.error();
        auto result = job.work.take();
        if (! completed || result == nullptr || result->error.isNotEmpty())
        {
            statusLabel.setText (! completed ? "Vocal preparation cancelled; no export was started."
                : workerError.isNotEmpty() ? workerError
                : result != nullptr && result->error.isNotEmpty() ? result->error
                : "Vocal preparation failed; no export was started.", dontSendNotification);
            return false;
        }
        if (model.state != capturedProject
            || ! vocalRenderCache.acceptExport (model, requests, std::move (*result)))
        {
            statusLabel.setText ("Project, vocal edits or source media changed during preparation. Retry the export.",
                                 dontSendNotification);
            return false;
        }
        return true;
    }

    void MainComponent::invalidateVocalRendersForSource (const String& sourceId)
    {
        vocalRenderCache.invalidateSource (sourceId);
    }

    void MainComponent::saveClipGrooveTemplate (ValueTree audioClip,
                                                 std::vector<double> transientTimes,
                                                 double stepBeats)
    {
        if (! audioClip.isValid() || stepBeats <= 0.0)
            return;

        // Convert detected output-time transients into musical quarter notes
        // before learning the offsets. That removes tempo-map acceleration
        // from the performance feel instead of baking it into the template.
        const double clipStart = model.clipStartSeconds (audioClip);
        const double clipStartQ = model.secondsToBeats (clipStart);
        std::vector<double> musicalTimes;
        for (double time : transientTimes)
            if (time >= 0.0 && time <= model.clipLengthSeconds (audioClip) + 1.0e-8)
                musicalTimes.push_back (
                    model.secondsToBeats (clipStart + time) - clipStartQ);

        if (musicalTimes.size() < 2)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Not enough transients",
                "At least two usable transient hits are needed to learn a groove. "
                "Try trimming closer to the performance or adding warp markers first.");
            return;
        }

        const auto meter = model.timeSignatureMap().atQuarter (clipStartQ);
        const double barQuarters = (double) meter.num * 4.0 / (double) meter.den;
        const int cycle = jlimit (2, 128,
            roundToInt ((float) (barQuarters / stepBeats)));
        const auto learned = music::extractGroove (musicalTimes, stepBeats, cycle);
        if (! learned.valid())
            return;

        const auto division = stepBeats <= 0.251 ? "1/16" : "1/8";
        const auto baseName = audioClip.getProperty (ids::name, "Audio").toString();
        auto item = model.addGrooveTemplate (baseName + " " + division + " Groove",
                                             stepBeats, learned);
        if (! item.isValid())
            return;

        statusLabel.setText (juce::String::fromUTF8 ("Saved project groove “")
                             + item.getProperty (ids::name).toString()
                             + juce::String::fromUTF8 ("” · load it from MIDI Quantize"),
                             dontSendNotification);
        AccessibilityHandler::postAnnouncement (
            "Saved " + item.getProperty (ids::name).toString()
                + " project groove. Load it from the MIDI Quantize menu.",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void MainComponent::sendClipSlicesToSampler (ValueTree audioClip,
                                                   std::vector<double> boundaries)
    {
        const auto plan = sliceplan::make (model.clipLengthSeconds (audioClip),
                                           std::move (boundaries), 36, 92);
        if (plan.tooMany)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Too many sampler slices",
                "A sampler map starting at C1 can hold up to 92 slices. "
                "Choose a coarser division or trim the clip first.");
            return;
        }
        if (plan.segments.size() < 2)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "No slices found",
                "No usable cut points were found in this clip. Try a beat division instead.");
            return;
        }

        PluginDescription samplerDescription;
        bool foundSampler = false;
        for (const auto& desc : pluginHost.getKnownPlugins().getTypes())
            if (desc.name == "Dish Soap Sampler" && pluginHost.isPluginEnabled (desc))
            {
                samplerDescription = desc;
                foundSampler = true;
                break;
            }
        if (! foundSampler)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Sampler unavailable",
                "Dish Soap Sampler is not in the enabled plugin list. "
                "Install or rescan the bundled plugins, then try again.");
            return;
        }

        // The slice plan is in clip time, so cut the clip as it sounds
        // (stretch, warp and vocal edits included), not the source file.
        const auto rendered = renderClipAsHeard (audioClip, "Preparing sampler slices");
        const auto baseName = audioClip[ids::name].toString().isNotEmpty()
                                ? audioClip[ids::name].toString() : String ("Slice");
        const auto stateXml = rendered.audio != nullptr
            ? sampler_slices::makeState (*rendered.audio, rendered.sampleRate, plan.segments, baseName)
            : nullptr;
        if (stateXml == nullptr)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Slice failed",
                rendered.error.isNotEmpty() ? rendered.error
                                            : String ("A slice of the clip could not be read."));
            return;
        }

        MemoryBlock samplerState;
        AudioProcessor::copyXmlToBinary (*stateXml, samplerState);
        if (samplerState.getSize() == 0)
            return;

        model.undo.beginNewTransaction ("Send slices to sampler");
        auto track = model.addSliceTriggerTrack (baseName,
                                                  model.clipStartSeconds (audioClip),
                                                  model.clipLengthSeconds (audioClip),
                                                  plan.segments);
        if (! track.isValid())
            return;
        model.setTrackGainDb (track, Decibels::gainToDecibels (
            (float) audioClip.getProperty (ids::gain, 1.0f)));
        model.addPlugin (track, PluginHost::descToXml (samplerDescription),
                         samplerDescription.name, pluginslot::instrument,
                         hosted_state::hostedStateFor (samplerDescription, samplerState)
                             .toBase64Encoding());
        statusLabel.setText ("Created " + String ((int) plan.segments.size())
                                 + " sampler slices on " + track[ids::name].toString(),
                             dontSendNotification);
    }

    // ── Chop to samples ─────────────────────────────────────────────────────
    namespace
    {
        // The slicer holds the whole piece of audio in memory.
        constexpr double maximumChopSeconds = 300.0;
    }

    MainComponent::RenderedClip MainComponent::renderClipAsHeard (ValueTree audioClip,
                                                                 const String& loadingMessage)
    {
        RenderedClip rendered;
        const auto source = model.getSourceById (audioClip[ids::contentRef].toString());
        if (! audioClip.isAChildOf (model.state) || ! source.isValid()
            || source[ids::type].toString() != "audio")
        {
            rendered.error = "This clip has no audio to slice.";
            return rendered;
        }
        auto loaded = loadSampleWithProgress (source[ids::id].toString(),
                                              File (source[ids::file].toString()), loadingMessage);
        if (loaded == nullptr || loaded->sampleRate <= 0.0)
        {
            rendered.error = "The clip's source audio could not be loaded.";
            return rendered;
        }

        // Trim, stretch, warp and vocal edits; not gain, fades or envelopes.
        const auto captured = clip_audio_edit::capture (model, audioClip);
        ClipAudioEditTask task (captured, loaded);
        task.runThread();
        if (! task.ok || task.audio.getNumSamples() < 2)
        {
            rendered.error = task.error.isNotEmpty() ? task.error : String ("The clip could not be rendered.");
            return rendered;
        }
        if (! clip_audio_edit::canCommit (model, audioClip, captured))
        {
            rendered.error = "The clip changed while it was prepared; try again.";
            return rendered;
        }
        rendered.audio = std::make_shared<AudioBuffer<float>> (std::move (task.audio));
        rendered.sampleRate = loaded->sampleRate;
        return rendered;
    }

    void MainComponent::openSliceEditorForClip (ValueTree audioClip)
    {
        if (! audioClip.hasType (ids::Clip) || ! audioClip.isAChildOf (model.state))
            return;
        const auto source = model.getSourceById (audioClip[ids::contentRef].toString());
        if (! source.isValid() || source[ids::type].toString() != "audio")
            return;
        if (model.clipLengthSeconds (audioClip) > maximumChopSeconds)
        {
            statusLabel.setText ("Chop to samples takes up to 5 minutes of audio. Trim the clip first.",
                                 dontSendNotification);
            return;
        }

        const auto rendered = renderClipAsHeard (audioClip, "Preparing the clip for slicing");
        if (rendered.audio == nullptr)
        {
            statusLabel.setText (rendered.error, dontSendNotification);
            return;
        }

        SliceEditor::Source slicing;
        slicing.audio = rendered.audio;
        slicing.sampleRate = rendered.sampleRate;
        slicing.name = audioClip[ids::name].toString().isNotEmpty() ? audioClip[ids::name].toString()
                                                                    : String ("Clip");
        const double clipStart = model.clipStartSeconds (audioClip);
        const double startQuarter = model.secondsToBeats (clipStart);
        slicing.secondsAtBeat = [map = model.tempoMap(), startQuarter] (double beats)
        {
            return map.secondsBetween (startQuarter, startQuarter + beats);
        };
        const auto meter = model.timeSignatureMap().atQuarter (startQuarter);
        slicing.beatsPerBar = meter.num * 4.0 / (double) jmax (1, meter.den);
        slicing.bpm = model.getBpm();
        slicing.samplesFolder = settings.getSamplesFolder();
        openSliceEditor (std::move (slicing), clipStart);
    }

    void MainComponent::openSliceEditorForFile (const File& file)
    {
        class ReadJob final : public ThreadWithProgressWindow
        {
        public:
            explicit ReadJob (File f)
                : ThreadWithProgressWindow ("Reading audio for slicing...", true, true), file (std::move (f)) {}

            void run() override
            {
                AudioFormatManager formats;
                formats.registerBasicFormats();
                std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
                if (reader == nullptr || ! validSampleDimensions (*reader))
                {
                    error = "Couldn't read " + file.getFileName() + " as audio.";
                    return;
                }
                if ((double) reader->lengthInSamples / reader->sampleRate > maximumChopSeconds)
                {
                    error = "Chop to samples takes up to 5 minutes of audio; "
                          + file.getFileName() + " is longer.";
                    return;
                }
                // Up to stereo: more channels than that keep the first two.
                const int channels = (int) jmin (2u, reader->numChannels);
                const int total = (int) reader->lengthInSamples;
                auto buffer = std::make_shared<AudioBuffer<float>> (channels, total);
                constexpr int chunk = 1 << 16;
                AudioBuffer<float> scratch ((int) reader->numChannels, chunk);
                for (int done = 0; done < total; done += chunk)
                {
                    if (threadShouldExit())
                        return;
                    const int n = jmin (chunk, total - done);
                    if (! reader->read (&scratch, 0, n, done, true, true))
                    {
                        error = "Couldn't read " + file.getFileName() + ".";
                        return;
                    }
                    for (int c = 0; c < channels; ++c)
                        buffer->copyFrom (c, done, scratch, c, 0, n);
                    setProgress ((double) (done + n) / jmax (1, total));
                }
                audio = std::move (buffer);
                rate = reader->sampleRate;
            }

            File file;
            std::shared_ptr<AudioBuffer<float>> audio;
            double rate = 0.0;
            String error;
        };

        if (! file.existsAsFile())
            return;
        ReadJob job (file);
        const bool finished = job.runThread();
        if (! finished || job.audio == nullptr || job.audio->getNumSamples() < 2)
        {
            statusLabel.setText (job.error.isNotEmpty() ? job.error : String ("Reading the file was cancelled."),
                                 dontSendNotification);
            return;
        }

        // A file brings no tempo: grids use the BPM in the window, which
        // starts at the project tempo. A MIDI clip starts at the playhead.
        SliceEditor::Source slicing;
        slicing.audio = job.audio;
        slicing.sampleRate = job.rate;
        slicing.name = file.getFileNameWithoutExtension();
        const double origin = engine.getPlayheadSeconds();
        const auto meter = model.timeSignatureMap().atQuarter (model.secondsToBeats (origin));
        slicing.beatsPerBar = meter.num * 4.0 / (double) jmax (1, meter.den);
        slicing.bpm = model.getBpm();
        slicing.samplesFolder = settings.getSamplesFolder();
        openSliceEditor (std::move (slicing), origin);
    }

    void MainComponent::chopAudioFileInteractive()
    {
        chooser = std::make_unique<FileChooser> ("Choose an audio file to chop into samples",
                                                 settings.getSamplesFolder(),
                                                 samples.getWildcardPatterns());
        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this] (const FileChooser& fc)
            {
                if (fc.getResult().existsAsFile())
                    openSliceEditorForFile (fc.getResult());
            });
    }

    void MainComponent::openSliceEditor (SliceEditor::Source slicing, double midiClipStartSeconds)
    {
        const auto title = String::fromUTF8 ("Chop to samples \xE2\x80\x94 ") + slicing.name;
        auto panel = std::make_unique<SliceEditor> (std::move (slicing));
        auto* slicer = panel.get();
        slicer->onAudition = [this] (AudioBuffer<float> audio, double rate)
        {
            auto preview = std::make_shared<LoadedSample>();
            preview->buffer = std::move (audio);
            preview->sampleRate = rate;
            preview->lengthSeconds = preview->buffer.getNumSamples() / rate;
            engine.startPreview (std::move (preview));
        };
        slicer->onStopAudition = [this] { engine.stopPreview(); };
        slicer->onSaved = [this] (const File& folder, const Array<File>& files)
        {
            browser.showFolder (folder);
            statusLabel.setText ("Saved " + String (files.size()) + " slices to "
                                     + folder.getFullPathName() + ".", dontSendNotification);
        };
        slicer->drumMachineTargets = [this] { return drumMachineTargets(); };
        slicer->onSendToDrumMachine = [this, midiClipStartSeconds] (SliceEditor::SendRequest request)
        {
            return sendSlicesToDrumMachine (request, midiClipStartSeconds);
        };
        slicer->refreshTargets();
        showFloating (title, std::move (panel));
        slicer->focusWaveform();   // the window's first focus is its close button
    }

    std::optional<PluginDescription> MainComponent::enabledBundledPlugin (const String& name)
    {
        for (const auto& description : pluginHost.getKnownPlugins().getTypes())
            if (description.name == name && pluginHost.isPluginEnabled (description))
                return description;
        return std::nullopt;
    }

    std::vector<SliceEditor::DrumMachineTarget> MainComponent::drumMachineTargets()
    {
        std::vector<SliceEditor::DrumMachineTarget> targets;
        for (const auto track : model.tracks())
        {
            const auto node = ProjectModel::getInstrument (track);
            const auto description = node.isValid() ? PluginHost::descFromXml (node[ids::desc].toString())
                                                    : nullptr;
            if (description == nullptr || ! drum_kit::isDrumMachine (description->name)
                || instances.count (node[ids::id].toString()) == 0)
                continue;
            targets.push_back ({ track[ids::id].toString(), "Fill " + track[ids::name].toString() });
        }
        return targets;
    }

    String MainComponent::sendSlicesToDrumMachine (const SliceEditor::SendRequest& request,
                                                   double midiClipStartSeconds)
    {
        const int count = jmin ((int) request.slices.size(), drum_kit::numPads,
                                request.sliceNames.size(), (int) request.ranges.size());
        if (count == 0)
            return "There are no slices to send.";

        std::vector<drum_kit::Slice> pads;
        for (int i = 0; i < count; ++i)
            pads.push_back ({ request.sliceNames[i], &request.slices[(size_t) i], request.sampleRate });
        auto segmentsFor = [&request, count] (const std::vector<int>& notes)
        {
            std::vector<sliceplan::Segment> segments;
            for (int i = 0; i < count; ++i)
                segments.push_back ({ request.ranges[(size_t) i].first, request.ranges[(size_t) i].second,
                                      notes[(size_t) i] });
            return segments;
        };
        const auto padRange = count == 1 ? String ("pad 1") : "pads 1 to " + String (count);
        // DrumMachine keeps its samples in its state, which an isolated
        // plug-in worker takes only up to a limit.
        auto sizeNote = [] (const MemoryBlock& state)
        {
            if ((std::int64_t) state.getSize() <= plugin_sandbox::maximumStateBytes)
                return String();
            return " The kit is " + String (roundToInt ((double) state.getSize() / (1024.0 * 1024.0)))
                 + " MB, more than the 16 MB an isolated plug-in can load, so this DrumMachine can't "
                   "run isolated; fewer or shorter slices make a smaller kit.";
        };

        // Read back what DrumMachine now holds, so a hand-off that did not land
        // is reported instead of leaving an empty kit behind.
        auto padsLoaded = [this] (const String& nodeId)
        {
            const auto found = instances.find (nodeId);
            if (found == instances.end() || found->second == nullptr)
                return -1;
            MemoryBlock state;
            found->second->getStateInformation (state);
            const auto kit = hosted_state::pluginXml (state);
            return kit != nullptr ? drum_kit::countPadsWithSamples (*kit) : -1;
        };

        if (request.trackId.isEmpty())
        {
            const auto description = enabledBundledPlugin (drum_kit::pluginName);
            if (! description.has_value())
                return "DrumMachine isn't in the enabled plug-in list. Install or rescan the bundled "
                       "plug-ins, then try again.";

            const auto kit = drum_kit::newKit (pads);
            const auto state = hosted_state::hostedStateFor (*description, hosted_state::binaryFromXml (*kit));
            std::vector<int> notes;
            for (int i = 0; i < count; ++i)
                notes.push_back (drum_kit::firstSliceNote + i);

            model.undo.beginNewTransaction ("Send slices to DrumMachine");
            auto track = model.addSliceTriggerTrack (request.name, midiClipStartSeconds, request.lengthSeconds,
                                                     segmentsFor (notes), request.sliceNames, request.addMidiClip);
            if (! track.isValid())
                return "The DrumMachine track couldn't be created.";
            const auto node = model.addPlugin (track, PluginHost::descToXml (*description), description->name,
                                               pluginslot::instrument, state.toBase64Encoding());
            syncPluginInstances();
            rebuildEngineState();

            const auto trackName = track[ids::name].toString();
            if (padsLoaded (node[ids::id].toString()) < count)
                return "Created " + trackName + ", but DrumMachine didn't load the slices. "
                       "Check the Plugin Manager, then try again.";
            return "Created " + trackName + ": DrumMachine " + padRange + " hold the slices"
                 + (request.addMidiClip ? ", and a MIDI clip plays them." : ".")
                 + " Undo removes the track." + sizeNote (state);
        }

        auto track = model.getTrackById (request.trackId);
        const auto node = track.isValid() ? ProjectModel::getInstrument (track) : ValueTree();
        const auto nodeId = node[ids::id].toString();
        const auto found = instances.find (nodeId);
        if (! node.isValid() || found == instances.end() || found->second == nullptr)
            return "That DrumMachine isn't loaded any more. Choose another or make a new track.";

        MemoryBlock before;
        found->second->getStateInformation (before);
        auto kit = hosted_state::pluginXml (before);
        if (kit == nullptr || drum_kit::fillPads (*kit, pads, request.emptyOtherPads) < 0)
            return "That plug-in's state isn't DrumMachine's, so its pads were left alone.";
        const auto after = hosted_state::withPluginState (before, hosted_state::binaryFromXml (*kit));
        const auto notes = drum_kit::padNotes (*kit);

        model.undo.beginNewTransaction ("Send slices to DrumMachine");
        if (! model.undo.perform (new PluginStateChange (pluginStateApplier, nodeId, before, after)))
            return "DrumMachine didn't take the slices.";
        if (ProjectModel::getDrumMap (track).isValid())
        {
            std::vector<std::pair<int, String>> labels;
            for (int i = 0; i < count && i < (int) notes.size(); ++i)
                labels.push_back ({ notes[(size_t) i], request.sliceNames[i] });
            model.labelDrumPads (track, labels);
        }
        if (request.addMidiClip && (int) notes.size() >= count)
            model.addSliceTriggerClip (track, request.name + " Slices", midiClipStartSeconds,
                                       request.lengthSeconds, segmentsFor (notes));
        rebuildEngineState();

        const auto trackName = track[ids::name].toString();
        if (padsLoaded (nodeId) < count)
            return "DrumMachine on " + trackName + " didn't load every slice. Undo puts the old kit back.";
        return "Filled DrumMachine " + padRange + " on " + trackName
             + (request.emptyOtherPads ? " and emptied the rest" : "")
             + (request.addMidiClip ? ", with a MIDI clip that plays them." : ".")
             + " Undo puts the old kit back." + sizeNote (after);
    }

    void MainComponent::showAutoSamplerSetup (ValueTree track)
    {
        if (model.tracks().indexOf (track) < 0
            || track[ids::kind].toString() != "midi"
            || ! ProjectModel::getInstrument (track).isValid())
        {
            statusLabel.setText ("Auto-sampling needs a MIDI track with an instrument.",
                                 dontSendNotification);
            return;
        }

        auto panel = std::make_unique<AutoSamplerPanel> (track[ids::name].toString());
        auto* panelPtr = panel.get();
        Component::SafePointer<FloatingWindow> window (
            showFloating ("Auto-sample instrument", std::move (panel)));
        auto close = [window]() mutable
        {
            MessageManager::callAsync ([window]() mutable
                { if (window != nullptr && window->onClose) window->onClose(); });
        };
        panelPtr->onCancel = close;
        panelPtr->onConfirm = [this, track, close] (const autosampler::Settings& chosen) mutable
        {
            close();
            autoSampleTrack (track, chosen);
        };
    }

    void MainComponent::autoSampleTrack (ValueTree track,
                                          const autosampler::Settings& captureSettings)
    {
        const int trackIndex = model.tracks().indexOf (track);
        const auto validation = autosampler::validate (captureSettings);
        if (trackIndex < 0 || validation.failed())
        {
            AlertWindow::showMessageBoxAsync (
                MessageBoxIconType::WarningIcon, "Auto-sampler setup changed",
                trackIndex < 0 ? "The source track no longer exists."
                               : validation.getErrorMessage());
            return;
        }
        if (engine.isRecording() || exporting.load())
        {
            statusLabel.setText ("Stop recording or exporting before auto-sampling.",
                                 dontSendNotification);
            return;
        }

        auto instrumentNode = ProjectModel::getInstrument (track);
        if (! instrumentNode.isValid()
            || ! (bool) instrumentNode.getProperty (ids::enabled, true))
        {
            statusLabel.setText ("Enable an instrument on this track before auto-sampling.",
                                 dontSendNotification);
            return;
        }

        const double rate = deviceManager.getCurrentAudioDevice() != nullptr
            ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate() : hostSampleRate;
        const auto plan = autosampler::makePlan (captureSettings);
        const double estimatedBytes = (double) plan.size()
            * (captureSettings.holdSeconds + captureSettings.releaseSeconds)
            * rate * 2.0 * sizeof (float);
        if (estimatedBytes > 768.0 * 1024.0 * 1024.0)
        {
            AlertWindow::showMessageBoxAsync (
                MessageBoxIconType::WarningIcon, "Capture is too large",
                "This map would need about "
                    + File::descriptionOfSizeInBytes ((juce::int64) estimatedBytes)
                    + " in memory. Increase note spacing, reduce velocity layers, or shorten "
                      "the note/release times so capture stays below 768 MiB.");
            return;
        }

        PluginDescription samplerDescription;
        bool foundSampler = false;
        for (const auto& description : pluginHost.getKnownPlugins().getTypes())
            if (description.name == "Dish Soap Sampler"
                && pluginHost.isPluginEnabled (description))
            {
                samplerDescription = description;
                foundSampler = true;
                break;
            }
        if (! foundSampler)
        {
            AlertWindow::showMessageBoxAsync (
                MessageBoxIconType::WarningIcon, "Sampler unavailable",
                "Dish Soap Sampler is not in the enabled plugin list. Install or rescan the "
                "bundled plugins, then try again.");
            return;
        }

        std::vector<std::shared_ptr<AudioPluginInstance>> channelProcessors;
        int latencySamples = 0;
        for (const auto pluginNode : ProjectModel::getPlugins (track))
        {
            if (! (bool) pluginNode.getProperty (ids::enabled, true))
                continue;
            const auto found = instances.find (pluginNode[ids::id].toString());
            if (found == instances.end() || found->second == nullptr)
            {
                AlertWindow::showMessageBoxAsync (
                    MessageBoxIconType::WarningIcon, "Instrument channel unavailable",
                    "A plugin on this track is missing or has not loaded. Restore the channel "
                    "before auto-sampling so the result cannot silently omit processing.");
                return;
            }
            latencySamples += found->second->getLatencySamples();
            channelProcessors.push_back (found->second);
        }

        const double resumePosition = engine.getPlayheadSeconds();
        const bool resumePlaying = engine.isPlaying();
        engine.stop();
        exporting.store (true);
        exportTapPreFader = true;
        setStemExportTarget (trackIndex, true);

        autosampler::CaptureJob job (
            engine, rate, hostBlockSize, trackIndex, captureSettings,
            std::move (channelProcessors), latencySamples, resumePosition);
        const bool finished = job.runThread();

        engine.clearOfflineMidiProbe();
        setStemExportTarget (-1, false);
        exportTapPreFader = false;
        exporting.store (false);
        rebuildEngineState();
        engine.seekSeconds (resumePosition);
        if (resumePlaying) engine.play(); else engine.stop();

        if (! finished || ! job.completed())
        {
            const auto detail = job.getFailure().isNotEmpty()
                ? " " + job.getFailure() : String();
            statusLabel.setText ("Auto-sampler capture cancelled or failed." + detail,
                                 dontSendNotification);
            return;
        }

        float capturedPeak = 0.0f;
        for (const auto& captured : job.getCaptures())
            for (int channel = 0; channel < captured.audio.getNumChannels(); ++channel)
                capturedPeak = jmax (capturedPeak, captured.audio.getMagnitude (
                    channel, 0, captured.audio.getNumSamples()));
        if (capturedPeak < Decibels::decibelsToGain (-90.0f))
        {
            AlertWindow::showMessageBoxAsync (
                MessageBoxIconType::WarningIcon, "Auto-sampler captured silence",
                "The instrument channel produced no audible signal. No Sampler track was created.");
            return;
        }

        XmlElement stateXml ("DishSoapSampler");
        stateXml.setAttribute ("version", 3);
        auto* zonesXml = stateXml.createNewChildElement ("Zones");
        const auto sourceName = track[ids::name].toString().isNotEmpty()
            ? track[ids::name].toString() : String ("Instrument");
        for (const auto& captured : job.getCaptures())
        {
            const auto& zone = captured.mapping;
            auto* item = zonesXml->createNewChildElement ("Zone");
            item->setAttribute ("name", sourceName + " "
                + MidiMessage::getMidiNoteName (zone.rootNote, true, true, 3)
                + " v" + String (zone.triggerVelocity));
            item->setAttribute ("rate", rate);
            item->setAttribute ("keyLow", zone.lowNote);
            item->setAttribute ("keyHigh", zone.highNote);
            item->setAttribute ("velLow", zone.lowVelocity);
            item->setAttribute ("velHigh", zone.highVelocity);
            item->setAttribute ("root", zone.rootNote);
            item->setAttribute ("rr", 0);
            item->setAttribute ("tune", 0.0);
            item->setAttribute ("gainDb", 0.0);
            item->setAttribute ("globalRoot", false);
            item->setAttribute ("playbackOverride", false);
            item->setAttribute ("pitchTracking", true);
            item->addTextElement (encodeAudioBase64 (captured.audio, rate));
        }

        MemoryBlock samplerState;
        AudioProcessor::copyXmlToBinary (stateXml, samplerState);
        if (samplerState.getSize() == 0)
        {
            statusLabel.setText ("Auto-sampler could not assemble the embedded instrument.",
                                 dontSendNotification);
            return;
        }

        model.undo.beginNewTransaction ("Create auto-sampled instrument");
        auto outputTrack = model.addMidiTrack (sourceName + " Auto Sampler");
        model.addPlugin (outputTrack, PluginHost::descToXml (samplerDescription),
                         samplerDescription.name, pluginslot::instrument,
                         hosted_state::hostedStateFor (samplerDescription, samplerState)
                             .toBase64Encoding());
        syncPluginInstances();
        rebuildEngineState();
        statusLabel.setText ("Captured " + String ((int) job.getCaptures().size())
            + " zones from \"" + sourceName + "\" onto "
            + outputTrack[ids::name].toString() + ". Undo removes the new instrument.",
            dontSendNotification);
        AccessibilityHandler::postAnnouncement (
            "Auto-sampler created " + String ((int) job.getCaptures().size())
                + " zones on " + outputTrack[ids::name].toString() + ".",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    // ── Dish Soap Audio round-trip ───────────────────────────────────────────
    void MainComponent::sendClipToAudioEditor (juce::ValueTree clip)
    {
        const auto source = model.getSourceById (clip[ids::contentRef]);
        if (! source.isValid() || source[ids::type].toString() != "audio") return;
        const auto exe = findAudioEditorBinary();
        if (exe == juce::File())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Dish Soap Audio not found",
                "Install Dish Soap Audio next to Dish Soap (or build the DishSoapAudio target). "
                "The clip has not been changed.");
            return;
        }
        auto loaded = loadSampleWithProgress (
            source[ids::id].toString(), File (source[ids::file].toString()),
            "Preparing external edit");
        if (loaded == nullptr || loaded->getNumSamples() <= 0 || loaded->getNumChannels() <= 0)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Open in Dish Soap Audio", "Couldn't load this clip's audio file.");
            return;
        }

        // Print vocal/elastic source processing into an independent float copy.
        // Gain/fades/automation stay on the clip; linked clips and originals are untouched.
        const auto captured = clip_audio_edit::capture (model, clip);
        const double rate = loaded->sampleRate;
        const auto dir = projectFile != File()
            ? projectFile.getParentDirectory().getChildFile ("Edits")
            : File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Dish Soap Edits");
        const auto base = File::createLegalFileName (
            clip[ids::name].toString().isNotEmpty() ? clip[ids::name].toString() : "clip");
        const auto out = dir.getNonexistentChildFile (base + "_edit", ".wav");
        const auto safe = Component::SafePointer<MainComponent> (this);
        ClipAudioEditTask task (captured, loaded, {}, out);
        task.runThread();
        if (safe == nullptr) { out.deleteFile(); return; }
        if (! task.ok || ! clip_audio_edit::canCommit (model, clip, captured))
        {
            out.deleteFile();
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Open in Dish Soap Audio", task.error.isNotEmpty() ? task.error
                    : "The clip changed during rendering. Nothing was replaced.");
            return;
        }
        if (! audioEditorProcess.start (StringArray { exe.getFullPathName(), out.getFullPathName() }))
        {
            out.deleteFile();
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Open in Dish Soap Audio", "The editor could not start. The clip has not been changed.");
            return;
        }
        const auto newId = clip_audio_edit::commit (model, clip, captured, out,
            task.audio.getNumSamples() / rate, "Open in Dish Soap Audio");
        if (newId.isEmpty())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Clip changed", "The editable copy was opened at " + out.getFullPathName()
                    + ", but the source changed before it could be attached. The original clip remains.");
            return; // The editor owns the open copy now; do not delete it.
        }
        // commit() creates a new Source id. Prepare that exact cache key before
        // rebuilding; otherwise the non-blocking snapshot correctly treats the
        // brand-new source as unavailable and the edited clip starts silent.
        const auto preparedEdit = loadSampleWithProgress (
            newId, out, "Preparing external edit");
        externalEdits.push_back ({ newId, out, out.getLastModificationTime() });
        rebuildEngineState();
        statusLabel.setText (preparedEdit != nullptr
            ? "Editing the rendered clip in Dish Soap Audio - saves update it automatically; Undo restores the original edits."
            : "The editable copy is open in Dish Soap Audio; press Play to retry loading it here.",
            dontSendNotification);
    }

    juce::File MainComponent::findAudioEditorBinary()
    {
        const auto appFile = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
        auto exeInside = [] (const juce::File& app)
        {
           #if JUCE_MAC
            return app.getChildFile ("Contents/MacOS/Dish Soap Audio");
           #else
            return app;   // Windows/Linux: the binary itself
           #endif
        };

       #if JUCE_MAC
        const char* appName = "Dish Soap Audio.app";
       #elif JUCE_WINDOWS
        const char* appName = "Dish Soap Audio.exe";
       #else
        const char* appName = "Dish Soap Audio";
       #endif

        // Installed layout: the editor sits next to the DAW.
        if (auto exe = exeInside (appFile.getSiblingFile (appName)); exe.existsAsFile())
            return exe;

        // Dev build tree: .../build/src/app/DishSoapApp_artefacts/<Config>/<app>
        //             ->  .../build/src/audio/DishSoapAudio_artefacts/<Config>/<app>
        const auto config = appFile.getParentDirectory().getFileName();
        const auto dev = appFile.getParentDirectory()      // <Config>
                             .getParentDirectory()          // DishSoapApp_artefacts
                             .getParentDirectory()          // app
                             .getParentDirectory()          // src
                             .getChildFile ("audio/DishSoapAudio_artefacts")
                             .getChildFile (config)
                             .getChildFile (appName);
        if (auto exe = exeInside (dev); exe.existsAsFile())
            return exe;
        return {};
    }

    void MainComponent::pollExternalEdits()
    {
        for (auto it = externalEdits.begin(); it != externalEdits.end();)
        {
            if (! model.getSourceById (it->sourceId).isValid())
            {
                it = externalEdits.erase (it);   // clip/source gone (undo, delete)
                continue;
            }
            const auto m = it->file.getLastModificationTime();
            if (m != it->mtime && it->file.existsAsFile())
            {
                it->mtime = m;
                samples.invalidate (it->sourceId);
                invalidateVocalRendersForSource (it->sourceId);
                timeline.invalidateThumbnail (it->file);  // redraw the waveform
                // This timer observed a save made by the external editor. Use
                // the same visible/cancellable worker as every explicit cold
                // load instead of decoding inside the timer callback.
                const auto reloaded = loadSampleWithProgress (
                    it->sourceId, it->file, "Reloading external edit");
                rebuildEngineState();
                statusLabel.setText (reloaded != nullptr
                                         ? "Reloaded " + it->file.getFileName()
                                               + " after external edit."
                                         : "External edit reload was cancelled; press Play to retry.",
                                     juce::dontSendNotification);
            }
            ++it;
        }
    }

    void MainComponent::openPluginManager()
    {
        auto panel = std::make_unique<PluginManagerPanel> (pluginHost, settings);
        panel->onRescanComplete = [safe = Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->retryAllMissingPlugins();
        };
        panel->onSandboxPreferenceChanged = [safe = Component::SafePointer<MainComponent> (this)]
        {
            if (safe == nullptr) return;
            safe->pluginWindows.clear();
            safe->sandboxRecovery.clear();
            safe->rebuildEngineState();
        };
        if (panel->getWidth() <= 0) panel->setSize (560, 460);
        showFloating ("Plugin manager", std::move (panel));
    }

    void MainComponent::openPluginEditor (const juce::String& nodeId)
    {
        if (auto win = pluginWindows.find (nodeId); win != pluginWindows.end())
        {
            win->second->toFront (true);
            return;
        }

        auto it = instances.find (nodeId);
        if (it == instances.end())
            return;

        if (const auto watcher = pluginStateWatchers.find (nodeId);
            watcher != pluginStateWatchers.end())
        {
            MemoryBlock currentState;
            it->second->getStateInformation (currentState);
            watcher->second->lastFingerprint = plugin_sandbox::fingerprintState (
                currentState.getData(), currentState.getSize());
            watcher->second->fingerprintValid = true;
            watcher->second->lastFallbackPollMilliseconds =
                Time::getMillisecondCounterHiRes();
        }

        const auto sandbox = sandboxRuntimes.find (nodeId);
        const bool useSafeIsolatedEditor = sandbox != sandboxRuntimes.end()
            && sandbox->second.process != nullptr
            && sandbox->second.process->isReady();
        const auto sandboxProcess = useSafeIsolatedEditor
            ? sandbox->second.process : std::shared_ptr<plugin_sandbox::Process>();
        const bool remoteNativeEditorAvailable = sandboxProcess != nullptr
            && sandboxProcess->hasNativeEditor()
            && ! sandboxProcess->isOfflineMode();

        // An actively isolated effect gets host-owned generic controls. Calling
        // createEditorAndMakeActive() here would execute the plugin's custom UI
        // code in the DAW and defeat editor-side crash protection.
        auto win = std::make_unique<PluginWindow> (*it->second,
            [this, nodeId] { pluginWindows.erase (nodeId); }, useSafeIsolatedEditor,
            remoteNativeEditorAvailable);
        if (remoteNativeEditorAvailable)
        {
            win->onOpenRemoteEditor = [this, nodeId, sandboxProcess]
            {
                // The worker's editor window stays above the main window too.
                if (sandboxProcess->openNativeEditor (desktop_windows::nativeWindowId (*this)))
                    statusLabel.setText (
                        "Opened the plugin's native UI in its isolated worker.",
                        dontSendNotification);
                else
                    statusLabel.setText (
                        "The isolated native editor is not available right now.",
                        dontSendNotification);
            };
            win->onCloseRemoteEditor = [sandboxProcess]
            {
                sandboxProcess->closeNativeEditor();
            };
        }

        win->onMidiLearnParameter = [this, nodeId] (int parameter)
        { requestMidiLearn ("plugin", nodeId, parameter); };
        win->onMidiLearnLastTouched = [this, nodeId]
        {
            auto found = lastTouchedPluginParam.find (nodeId);
            if (found == lastTouchedPluginParam.end())
            {
                statusLabel.setText (
                    "Touch a plugin parameter first, then choose MIDI > Learn last touched.",
                    juce::dontSendNotification);
                return;
            }
            requestMidiLearn ("plugin", nodeId, found->second);
        };
        win->onOpenMidiMappings = [this] { openMidiMappings(); };
        showDeviceWindow (std::move (win), nodeId);
    }

    void MainComponent::openNativeModuleWindow (const ValueTree& owner,
                                                ProjectModel::NativeModule module)
    {
        const auto key = nativeStripKey (owner, module);
        if (auto win = pluginWindows.find (key); win != pluginWindows.end())
        {
            win->second->toFront (true);
            return;
        }
        const auto processor = nativeStripProcessor (owner, module);
        if (processor == nullptr)
            return;

        if (const auto watcher = pluginStateWatchers.find (key);
            watcher != pluginStateWatchers.end())
        {
            MemoryBlock currentState;
            processor->getStateInformation (currentState);
            watcher->second->lastFingerprint = plugin_sandbox::fingerprintState (
                currentState.getData(), currentState.getSize());
            watcher->second->fingerprintValid = true;
            watcher->second->lastFallbackPollMilliseconds =
                Time::getMillisecondCounterHiRes();
        }

        const String moduleName = module == ProjectModel::NativeModule::eq ? "EQ"
                                : module == ProjectModel::NativeModule::compressor ? "Compressor"
                                                                                  : "Limiter";
        const auto ownerName = owner.hasType (ids::Master) ? String ("Master")
                                                           : owner[ids::name].toString();
        showDeviceWindow (std::make_unique<PluginWindow> (
                              *processor, ownerName + " " + moduleName,
                              [this, key] { pluginWindows.erase (key); }),
                          key);
    }

    void MainComponent::openDeviceWindow (const String& id)
    {
        ProjectModel::NativeModule module = ProjectModel::NativeModule::eq;
        if (nativeStripProcessors.count (id) != 0)
            if (const auto owner = nativeStripOwnerForKey (model, id, module); owner.isValid())
            {
                openNativeModuleWindow (owner, module);
                return;
            }
        openPluginEditor (id);
    }

    void MainComponent::closeNativeModuleWindow (const String& key)
    {
        // The window shows this processor's editor, so it must go before the
        // processor does.
        pluginWindows.erase (key);
    }

    void MainComponent::showDeviceWindow (std::unique_ptr<PluginWindow> win, const String& nodeId)
    {
        // Keys the plugin editor did not consume come back to the host, so the
        // QWERTY musical keyboard (and the transport shortcuts) keep working
        // while a plugin window has focus - including when it has been popped
        // out to its own OS window, where nothing would bubble otherwise.
        win->onUnhandledKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
        win->onKeyStateChanged = [this] { pollQwertyKeys(); };
        win->onStateChanged = [this, nodeId]
        {
            if (const auto watcher = pluginStateWatchers.find (nodeId);
                watcher != pluginStateWatchers.end())
                watcher->second->dirty.store (true, std::memory_order_release);
        };

        // The other devices on this one's track, as chips in its window: MIDI
        // effects, then the instrument, then audio effects, as the Devices
        // panel orders them. On the master the built-in EQ, Compressor and
        // Limiter come first, as they run before its inserts. Only devices
        // that are loaded get a chip.
        {
            ProjectModel::NativeModule nativeModule = ProjectModel::NativeModule::eq;
            const bool builtIn = nativeStripProcessors.count (nodeId) != 0
                && nativeStripOwnerForKey (model, nodeId, nativeModule).isValid();
            const auto masterPlugins = ProjectModel::getPlugins (model.master());
            auto plugins = builtIn ? masterPlugins
                                   : masterPlugins.getChildWithProperty (ids::id, nodeId).getParent();
            for (const auto track : model.tracks())
                if (! plugins.isValid())
                    plugins = ProjectModel::getPlugins (track)
                                  .getChildWithProperty (ids::id, nodeId).getParent();

            juce::StringArray names, chainIds;
            int current = -1;
            if (builtIn || (plugins.isValid() && plugins == masterPlugins))
                for (const auto module : { ProjectModel::NativeModule::eq,
                                           ProjectModel::NativeModule::compressor,
                                           ProjectModel::NativeModule::limiter })
                {
                    const auto key = nativeStripKey (model.master(), module);
                    if (nativeStripProcessors.count (key) == 0)
                        continue;
                    if (key == nodeId)
                        current = names.size();
                    names.add (module == ProjectModel::NativeModule::eq ? "EQ"
                               : module == ProjectModel::NativeModule::compressor ? "Compressor"
                                                                                  : "Limiter");
                    chainIds.add (key);
                }
            for (const char* slot : { pluginslot::midifx, pluginslot::instrument, pluginslot::audiofx })
                for (const auto device : plugins)
                {
                    const auto id = device[ids::id].toString();
                    if (device[ids::slot].toString() != slot || instances.find (id) == instances.end())
                        continue;
                    if (id == nodeId)
                        current = names.size();
                    names.add (device[ids::name].toString());
                    chainIds.add (id);
                }
            win->setDeviceChain (names, chainIds, current);
        }
        win->onPickDevice = [this, nodeId] (juce::String other)
        {
            // The next device's window opens where this one is, then this one
            // closes: it reads as the same window moving along the chain.
            juce::Point<int> where;
            bool placed = false;
            if (const auto here = pluginWindows.find (nodeId); here != pluginWindows.end())
            {
                where = here->second->getScreenPosition();
                placed = here->second->isOnDesktop();
            }
            openDeviceWindow (other);
            const auto opened = pluginWindows.find (other);
            if (opened == pluginWindows.end())
                return;   // that device is gone or not loaded: stay where we are
            if (placed && opened->second->isOnDesktop())
                opened->second->setTopLeftPosition (where);
            if (const auto here = pluginWindows.find (nodeId); here != pluginWindows.end())
                here->second->close();
        };

        auto* wp = win.get();
        win->onPoppedOut = [this, wp]
        {
            pluginWindowOwnerId = desktop_windows::nativeWindowId (*this);
            desktop_windows::keepAboveOwner (*wp, *this);
        };
        win->onRedock = [this, wp]
        {
            addAndMakeVisible (*wp);   // re-parents (removes it from the desktop)
            const auto area = floatingArea();
            wp->constrainToArea (area);
            wp->setTopLeftPosition (juce::jmax (area.getX(), area.getCentreX() - wp->getWidth() / 2),
                                    juce::jmax (area.getY(), area.getCentreY() - wp->getHeight() / 2));
            wp->toFront (true);
        };
        const auto pluginArea = floatingArea();
        win->constrainToArea (pluginArea);
        win->setTopLeftPosition (juce::jmax (pluginArea.getX(), pluginArea.getCentreX() - win->getWidth() / 2),
                                 juce::jmax (pluginArea.getY(), pluginArea.getCentreY() - win->getHeight() / 2));
        // First attach directly to the final native peer. Briefly adding the
        // custom AU view to MainComponent then popping it out would tear down
        // native resources in plugins that cannot survive view reparenting.
        win->setBounds (localAreaToGlobal (win->getBounds()));
        auto* shown = win.get();
        pluginWindows[nodeId] = std::move (win);

        // Open as a real floating OS window by default: separate OS windows can't
        // bleed into each other when they overlap (the compositor draws them on
        // independent layers) — the in-app overlay could. The title-bar button
        // docks it back into the frame if the user prefers that.
        shown->toggleDetach();
    }

    void MainComponent::keepPluginWindowsAboveMainWindow()
    {
        const auto ownerId = desktop_windows::nativeWindowId (*this);
        const bool ownerChanged = ownerId != 0 && ownerId != pluginWindowOwnerId;
        if (ownerChanged)
            pluginWindowOwnerId = ownerId;

        // Re-front them in their current JUCE order, so the one the user
        // last used stays on top of the others.
        auto& desktop = Desktop::getInstance();
        std::vector<PluginWindow*> popped;
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            for (auto& [nodeId, window] : pluginWindows)
                if (window != nullptr && desktop.getComponent (i) == window.get())
                    popped.push_back (window.get());

        for (auto* window : popped)
        {
            if (ownerChanged)   // the main window's native window was recreated
                desktop_windows::keepAboveOwner (*window, *this);
            desktop_windows::restoreAboveInDesktopOrder (*window);
        }
    }

    bool MainComponent::isOverPluginEditor (Point<int> screenPosition) const
    {
        // A plug-in window of ours, popped out or docked. JUCE's window order
        // matches the screen here (keepPluginWindowsAboveMainWindow).
        if (plugin_editor_drops::isOverMarkedEditor (screenPosition))
            return true;

        // An isolated plug-in's own editor is a window of the worker process,
        // unknown to JUCE: ask the window system what is really on top (X11).
        for (const auto& [nodeId, runtime] : sandboxRuntimes)
            if (runtime.process != nullptr
                && desktop_windows::isUnderPointer (runtime.process->getNativeEditorWindow()))
                return true;
        return false;
    }

    // ── Channel-strip presets ────────────────────────────────────────────────
    // The whole strip's SOUND as one file: fader, pan, input stage and the
    // plugin chain with each plugin's state. Lives beside the plugin presets.
    juce::File MainComponent::stripPresetFolder()
    {
        auto dir = File::getSpecialLocation (File::userDocumentsDirectory)
                       .getChildFile ("Dish Soap").getChildFile ("Channel Strips");
        dir.createDirectory();
        return dir;
    }

    void MainComponent::saveStripPreset (juce::ValueTree track)
    {
        if (! track.isValid())
            return;

        // Snapshot the live plugin state into the model FIRST, or the preset
        // would save the plugins as they were last persisted rather than as
        // they currently sound - which is the entire point of saving a strip.
        capturePluginStates();

        chooser = std::make_unique<FileChooser> (
            "Save channel strip",
            stripPresetFolder().getChildFile (track[ids::name].toString() + ".dishsoapstrip"),
            "*.dishsoapstrip");

        launchChooser (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
            [this, track] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File())
                    return;
                if (! file.hasFileExtension ("dishsoapstrip"))
                    file = file.withFileExtension ("dishsoapstrip");

                auto strip = ProjectModel::captureStripState (track);
                if (auto xml = strip.createXml(); xml != nullptr && xml->writeTo (file))
                    statusLabel.setText ("Saved channel strip: " + file.getFileNameWithoutExtension(),
                                         juce::dontSendNotification);
                else
                    statusLabel.setText ("Could not write that channel strip file.",
                                         juce::dontSendNotification);
            });
    }

    void MainComponent::loadStripPreset (juce::ValueTree track)
    {
        if (! track.isValid())
            return;

        chooser = std::make_unique<FileChooser> ("Load channel strip", stripPresetFolder(),
                                                 "*.dishsoapstrip");
        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this, track] (const FileChooser& fc)
            {
                const auto file = fc.getResult();
                if (! file.existsAsFile())
                    return;

                auto xml = juce::XmlDocument::parse (file);
                auto strip = xml != nullptr ? juce::ValueTree::fromXml (*xml) : juce::ValueTree();
                if (! strip.isValid() || ! strip.hasType ("StripPreset"))
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Load failed", file.getFileName() + " isn't a Dish Soap channel strip.");
                    return;
                }

                model.applyStripState (track, strip);
                // The chain changed wholesale, so the host has to build the new
                // instances and push a fresh snapshot before anything sounds.
                syncPluginInstances();
                rebuildEngineState();
                statusLabel.setText ("Loaded channel strip onto " + track[ids::name].toString(),
                                     juce::dontSendNotification);
            });
    }

    void MainComponent::loadPresetOntoTrack (juce::ValueTree track, const juce::File& presetFile)
    {
        if (! presetFile.existsAsFile())
            return;

        juce::String presetPlugin;
        if (auto xml = juce::XmlDocument::parse (presetFile))
            presetPlugin = xml->getStringAttribute ("plugin");

        // Try each plugin on the track; loadPreset only takes on the matching
        // one (it checks plugin identity), so the first success is the target.
        for (auto node : ProjectModel::getPlugins (track))
        {
            auto it = instances.find (node[ids::id].toString());
            if (it != instances.end() && it->second != nullptr
                && PresetManager::loadPreset (*it->second, presetFile))
            {
                if (const auto watcher = pluginStateWatchers.find (
                        node[ids::id].toString()); watcher != pluginStateWatchers.end())
                    watcher->second->dirty.store (true, std::memory_order_release);
                capturePluginStates();   // persist the loaded state into the model
                updateStatusText();
                return;
            }
        }

        // Nothing on this track can take the preset — tell the user why.
        auto* aw = new juce::AlertWindow ("Preset not loaded",
            track[ids::name].toString() + " has no \"" + presetPlugin
                + "\" plugin to load this preset into.\nAdd that plugin to the track first.",
            juce::MessageBoxIconType::InfoIcon);
        aw->addButton ("OK", 0, juce::KeyPress (juce::KeyPress::returnKey));
        aw->enterModalState (true, juce::ModalCallbackFunction::create ([] (int) {}), true);
    }

    // ── Model → engine ──────────────────────────────────────────────────────────
    void MainComponent::rebuildEngineState()
    {
        vocalRenderCache.synchronise (model);
        if (exporting.load (std::memory_order_acquire))
            ++offlineSandboxGeneration;
        syncPluginInstances();
        syncNativeStripProcessors();
        transportBar.setBpm (model.getBpm());   // keep the transport tempo in sync
        engine.setBpm (model.getBpm());          // hosted plugins (arp) sync to tempo
        const auto ts = model.getTimeSig();
        transportBar.setTimeSig (ts.num, ts.den);
        engine.setTimeSig (ts.num, ts.den);      // metronome accent on the downbeat

        // Message thread: walk the model, resolve each clip's Source to its
        // loaded audio, and publish an immutable snapshot to the audio thread.
        auto state = std::make_unique<EngineState>();
        state->vocalRendersReady = vocalRenderCache.ready();
        state->fillMode = model.getFillMode();
        state->tempoMap = model.tempoMap();
        state->timeSignatureMap = model.timeSignatureMap();

        // Track id → engine index (indices match model order and mixer strips).
        std::map<juce::String, int> indexOf;
        int idx = 0;
        for (const auto track : model.tracks())
            indexOf[track[ids::id].toString()] = idx++;

        int activeResampleCount = 0;
        for (const auto& target : audioTakeTargets)
            if (target->resampleSlot >= 0)
                activeResampleCount = juce::jmax (activeResampleCount,
                                                   target->resampleSlot + 1);
        state->resampleSourceIndices.assign ((size_t) activeResampleCount, -2);
        for (const auto& target : audioTakeTargets)
            if (target->resampleSlot >= 0 && target->resampleSlot < activeResampleCount)
            {
                int sourceIndex = -2;
                if (target->resampleSourceId == "master")
                    sourceIndex = -1;
                else if (indexOf.count (target->resampleSourceId))
                    sourceIndex = indexOf[target->resampleSourceId];
                state->resampleSourceIndices[(size_t) target->resampleSlot] = sourceIndex;
            }

        // Solo policy is resolved HERE (message thread). If anything is
        // soloed, only soloed AUDIO/MIDI tracks keep playing; buses/returns
        // stay open so the surviving signal still flows through them.
        // Two exceptions: a solo-safe track is never silenced by solo, and
        // soloing a bus or return lets through every track that feeds it (by
        // output routing or an enabled send, through any number of buses) -
        // otherwise a soloed bus had nothing left to play.
        bool anySolo = false;
        for (const auto track : model.tracks())
            anySolo = anySolo || ProjectModel::getTrackSolo (track);

        std::set<String> soloFeeders;
        if (anySolo)
        {
            std::map<String, std::vector<String>> feedersOf;   // destination -> sources
            for (const auto track : model.tracks())
            {
                const auto id = track[ids::id].toString();
                if (const auto out = ProjectModel::getTrackOutput (track); out.isNotEmpty())
                    feedersOf[out].push_back (id);
                for (const auto send : ProjectModel::getSends (track))
                    if ((bool) send.getProperty (ids::on, true))
                        feedersOf[send[ids::dest].toString()].push_back (id);
            }
            std::vector<String> pending;
            for (const auto track : model.tracks())
                if (ProjectModel::getTrackSolo (track))
                    pending.push_back (track[ids::id].toString());
            while (! pending.empty())
            {
                const auto destination = pending.back();
                pending.pop_back();
                if (const auto it = feedersOf.find (destination); it != feedersOf.end())
                    for (const auto& source : it->second)
                        if (soloFeeders.insert (source).second)
                            pending.push_back (source);
            }
        }

        std::vector<int> outputOf;                       // for the render order
        std::vector<std::pair<int,int>> sendEdges;
        // Auxiliary strips begin at a plugin output rather than at their
        // own track input. Keep that producer latency so PDC can align them
        // independently from the instrument's main-output insert chain.
        std::vector<int> pluginOutputSourceLatency ((size_t) idx, 0);

        // External hardware MIDI output port table (unique identifiers -> slot 0..15).
        std::vector<juce::String> midiOutPorts;
        auto resolveMidiOutPort = [&] (const juce::String& identifier) -> int
        {
            if (identifier.isEmpty())
                return -1;
            for (size_t i = 0; i < midiOutPorts.size(); ++i)
                if (midiOutPorts[i] == identifier)
                    return (int) i;
            if ((int) midiOutPorts.size() >= ExternalMidiOutput::maxPorts)
                return -1;
            midiOutPorts.push_back (identifier);
            return (int) midiOutPorts.size() - 1;
        };

        auto* activeAudioDevice = deviceManager.getCurrentAudioDevice();
        const auto activeDevOutMask = activeAudioDevice != nullptr
            ? activeAudioDevice->getActiveOutputChannels() : juce::BigInteger();
        const auto activeDevInMask  = activeAudioDevice != nullptr
            ? activeAudioDevice->getActiveInputChannels() : juce::BigInteger();
        const int monOffSnapshot = monitorOutputOffset.load (std::memory_order_relaxed);
        const int cueOffSnapshot = cueOutputOffset.load (std::memory_order_relaxed);
        const bool isOfflineExport = exporting.load (std::memory_order_acquire);

        for (const auto track : model.tracks())
        {
            const auto kind   = track[ids::kind].toString();
            const int  selfIx = indexOf[track[ids::id].toString()];
            ValueTree pluginOutputOwner;
            int pluginOutputOwnerIx = -1;
            if (const auto ref = ProjectModel::getTrackPluginRef (track); ref.isNotEmpty())
                if (auto node = model.getPluginNodeById (ref); node.isValid())
                {
                    pluginOutputOwner = node.getParent().getParent();
                    const auto ownerId = pluginOutputOwner[ids::id].toString();
                    if (indexOf.count (ownerId))
                        pluginOutputOwnerIx = indexOf[ownerId];
                }

            TrackVoice voice;
            voice.timingIdentity = track[ids::id].toString().hashCode64();
            voice.isMidi  = kind == "midi";
            const auto mpeZone = ProjectModel::getTrackMpeZone (track);
            if (voice.isMidi)
                for (const auto metadata : juce::MPEMessages::clearAllZones())
                    voice.mpeClear.push_back (metadata.getMessage());
            if (voice.isMidi && mpeZone.enabled)
            {
                voice.mpePitchRange = mpeZone.pitchRange;
                voice.mpeConfig = 1u | ((uint32_t) mpeZone.upper << 1u)
                                  | ((uint32_t) mpeZone.members << 2u)
                                  | ((uint32_t) mpeZone.pitchRange << 7u);
                voice.mpeSetup = voice.mpeClear;
                const auto setup = mpeZone.upper
                    ? juce::MPEMessages::setUpperZone (mpeZone.members, mpeZone.pitchRange, 2)
                    : juce::MPEMessages::setLowerZone (mpeZone.members, mpeZone.pitchRange, 2);
                for (const auto metadata : setup)
                    voice.mpeSetup.push_back (metadata.getMessage());
            }
            voice.gainDb  = ProjectModel::getTrackGainDb (track);
            voice.pan     = ProjectModel::getTrackPan (track);
            voice.stereoPan = ProjectModel::getTrackStereoPan (track);
            voice.dualPan   = ProjectModel::getTrackDualPan (track);
            voice.panLeft   = ProjectModel::getTrackPanLeft (track);
            voice.panRight  = ProjectModel::getTrackPanRight (track);
            voice.pfl       = ProjectModel::getTrackPfl (track);
            voice.trimDb    = ProjectModel::getTrackTrimDb (track);
            voice.invertPol = ProjectModel::getTrackPolarity (track);
            voice.hpHz      = ProjectModel::getTrackHighPassHz (track);

            // Automation OFF means the lanes are ignored: the fader you set is
            // the fader that plays. Leaving the points out of the snapshot is
            // the whole implementation - the audio thread already treats an
            // empty lane as "use the static value". Declared here because the
            // send loop below needs it too.
            const bool autoOff = ProjectModel::getTrackAutoMode (track)
                                     == ProjectModel::AutoMode::off;

            // VCA: a fader with no audio. Members carry the index; the VCA
            // itself renders nothing, so it stays silent and out of the way.
            // Folder tracks are pure organisation: like VCAs they own no
            // render node or master-summing path, but unlike VCAs they do not
            // alter member gain. Membership is deliberately absent here.
            voice.isVca = (kind == "vca" || kind == "folder");
            if (! voice.isVca)
                if (const auto v = ProjectModel::getTrackVca (track); indexOf.count (v))
                {
                    const auto controller = model.getTrackById (v);
                    if (controller.isValid() && controller[ids::kind].toString() == "vca")
                        voice.vcaIndex = indexOf[v];
                }

            const bool isOrdinarySource = kind == "audio" || kind == "midi";
            const bool isPluginOutputSource = pluginOutputOwnerIx >= 0;
            const bool sourceSoloed = ProjectModel::getTrackSolo (track)
                || (isPluginOutputSource && ProjectModel::getTrackSolo (pluginOutputOwner));
            const bool soloExempt = ProjectModel::getTrackSoloSafe (track)
                                 || soloFeeders.count (track[ids::id].toString()) > 0
                                 || (isPluginOutputSource
                                     && (ProjectModel::getTrackSoloSafe (pluginOutputOwner)
                                         || soloFeeders.count (pluginOutputOwner[ids::id].toString()) > 0));
            const bool soloGated = (isOrdinarySource || isPluginOutputSource)
                                && anySolo && ! sourceSoloed && ! soloExempt;
            const bool sourceMuted = isPluginOutputSource
                                  && ProjectModel::getTrackMute (pluginOutputOwner);
            voice.audible = ! ProjectModel::getTrackMute (track)
                         && ! sourceMuted && ! soloGated;

            // A direct track print keeps the complete graph alive for external
            // sidechains, but Solo is a monitoring decision and must not starve
            // those dependencies. Track mutes still mean silence; the target is
            // forced live because its restored/frozen track retains that mute.
            if (exportDirectTapTrack >= 0
                && (isOrdinarySource || isPluginOutputSource))
            {
                voice.audible = selfIx == exportDirectTapTrack
                              || (! ProjectModel::getTrackMute (track) && ! sourceMuted);
            }

            // Stem export: isolate a single source track (buses/returns stay
            // open so its signal still flows through its routing).
            if (exportSoloTrack >= 0 && (isOrdinarySource || isPluginOutputSource))
            {
                const bool selected = selfIx == exportSoloTrack
                    || (isPluginOutputSource && pluginOutputOwnerIx == exportSoloTrack);
                voice.audible = selected && ! ProjectModel::getTrackMute (track)
                    && (! isPluginOutputSource
                        || ! ProjectModel::getTrackMute (pluginOutputOwner));
            }

            // Consolidate renders the clips, not the channel: flatten the strip
            // so what lands on disk is what the clips themselves sound like.
            const bool dryTrack = (selfIx == exportDryTrack);
            if (dryTrack)
            {
                voice.gainDb = 0.0f;  voice.pan = 0.0f;  voice.trimDb = 0.0f;
                voice.stereoPan = false; voice.dualPan = false;
                voice.invertPol = false;  voice.hpHz = 0.0f;
                voice.audible = true;
            }

            // External hardware MIDI output + hardware audio insert (live only).
            if (! dryTrack && ! isOfflineExport)
            {
                if (voice.isMidi)
                {
                    const auto midiOutId = ProjectModel::getTrackMidiOutDevice (track);
                    voice.externalMidiPort = resolveMidiOutPort (midiOutId);
                    voice.externalMidiChannel = ProjectModel::getTrackMidiOutChannel (track);
                }

                const auto hwCfg = ProjectModel::getTrackHardwareInsert (track);
                if (hwCfg.isActive() && activeAudioDevice != nullptr)
                {
                    const int compactOut = hwCfg.numChannels == 1
                        ? outputrouting::compactChannelOffset (activeDevOutMask, hwCfg.outChannel)
                        : outputrouting::compactPairOffset (activeDevOutMask, hwCfg.outChannel);
                    const int compactIn = hwCfg.numChannels == 1
                        ? outputrouting::compactChannelOffset (activeDevInMask, hwCfg.inChannel)
                        : outputrouting::compactPairOffset (activeDevInMask, hwCfg.inChannel);
                    bool overlapsReserved = false;
                    if (compactOut >= 0)
                    {
                        for (int c = 0; c < hwCfg.numChannels; ++c)
                        {
                            const int ch = compactOut + c;
                            if ((ch >= monOffSnapshot && ch < monOffSnapshot + 2)
                                || (cueOffSnapshot >= 0 && ch >= cueOffSnapshot && ch < cueOffSnapshot + 2))
                                overlapsReserved = true;
                        }
                    }
                    if (compactOut >= 0 && compactIn >= 0 && ! overlapsReserved
                        && compactIn + hwCfg.numChannels <= PlaybackEngine::maxHardwareChannels)
                    {
                        voice.hwInsert.enabled        = true;
                        voice.hwInsert.outChannel     = compactOut;
                        voice.hwInsert.inChannel      = compactIn;
                        voice.hwInsert.numChannels    = hwCfg.numChannels;
                        voice.hwInsert.sendGain       = juce::Decibels::decibelsToGain (hwCfg.sendDb);
                        voice.hwInsert.returnGain     = juce::Decibels::decibelsToGain (hwCfg.returnDb);
                        voice.hwInsert.mix            = hwCfg.mix;
                        voice.hwInsert.latencySamples = hwCfg.latencySamples;
                    }
                }
            }

            // Output routing (id → index; unknown/missing id = master).
            const auto outId = ProjectModel::getTrackOutput (track);
            voice.outputIndex = indexOf.count (outId) ? indexOf[outId] : -1;
            outputOf.push_back (voice.outputIndex);

            // Sends (only the ones switched on reach the engine). A dry render,
            // a solo-gated track, or an excluded stem source takes none so its
            // pre-fader sends cannot leak into a soloed mix or another track's stem.
            const bool suppressSends = dryTrack
                || (exportDirectTapTrack < 0 && soloGated)
                || (exportSoloTrack >= 0 && (isOrdinarySource || isPluginOutputSource) && ! voice.audible);
            for (const auto send : suppressSends ? juce::ValueTree() : ProjectModel::getSends (track))
            {
                if (! (bool) send.getProperty (ids::on, true))
                    continue;
                const auto destId = send[ids::dest].toString();
                if (! indexOf.count (destId))
                    continue;

                SendTap tap;
                tap.destIndex = indexOf[destId];
                tap.levelDb   = (float) send.getProperty (ids::level, -6.0f);
                tap.preFader  = send[ids::prePost].toString() == "pre";
                tap.pan       = (float) send.getProperty (ids::pan, 0.0f);
                // Send lanes are keyed by destination, so re-routing a send
                // does not silently inherit the old destination's curve.
                if (! autoOff)
                    for (const auto point : ProjectModel::getLane (track, "send_" + destId))
                        tap.levelAuto.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                                   (float) point.getProperty (ids::curve, 0.0f) });
                sendEdges.emplace_back (selfIx, tap.destIndex);
                voice.sends.push_back (tap);
            }

            // Automation lanes → sorted plain-data breakpoints.
            auto extractLane = [&] (const juce::Identifier& param,
                                    std::vector<automation::Point>& out)
            {
                for (const auto point : ProjectModel::getLane (track, param))
                    out.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                     (float) point.getProperty (ids::curve, 0.0f) });
            };
            if (! dryTrack && ! autoOff)
            {
                extractLane (ids::mute,   voice.muteAuto);
                extractLane (ids::gainDb, voice.gainAuto);
                extractLane (ids::pan,    voice.panAuto);
                extractLane (ids::panLeft,  voice.panLeftAuto);
                extractLane (ids::panRight, voice.panRightAuto);
                extractLane (Identifier (ProjectModel::trimParamRef (ids::gainDb.toString())),
                             voice.gainTrimAuto);
                extractLane (Identifier (ProjectModel::trimParamRef (ids::pan.toString())),
                             voice.panTrimAuto);
                extractLane (Identifier (ProjectModel::trimParamRef (ids::panLeft.toString())),
                             voice.panLeftTrimAuto);
                extractLane (Identifier (ProjectModel::trimParamRef (ids::panRight.toString())),
                             voice.panRightTrimAuto);
            }

            // Insert chain → slots, emitted in staged order (midifx → instrument
            // → audiofx) so the engine routes MIDI through the stages. Instances
            // are shared with the `instances` map.
            std::vector<PluginSlot> midiSlots, instSlots, audioSlots;
            std::vector<juce::String> midiIds, instIds, audioIds;   // node ids, parallel to the buckets
            int nextPluginAuxBufferChannel = 0;
            for (const auto node : dryTrack ? juce::ValueTree() : ProjectModel::getPlugins (track))
            {
                auto it = instances.find (node[ids::id].toString());
                if (it == instances.end())
                    continue;

                PluginSlot slot;
                slot.instance = it->second;
                if (dynamic_cast<ClapHostChangeSource*> (it->second.get()) != nullptr)
                    slot.pluginBufferChannels = juce::jlimit (
                        2, PlaybackEngine::maxPluginBusChannels,
                        juce::jmax (it->second->getTotalNumInputChannels(),
                                    it->second->getTotalNumOutputChannels()));
                if (const auto sandbox = sandboxRuntimes.find (node[ids::id].toString());
                    sandbox != sandboxRuntimes.end()
                    && sandbox->second.process != nullptr
                    && sandbox->second.process->isReady()
                    && juce::approximatelyEqual (sandbox->second.sampleRate,
                                                 hostSampleRate)
                    && sandbox->second.blockSize == hostBlockSize)
                    slot.renderProxy = sandbox->second.process;
                slot.bypassed = ! (bool) node.getProperty (ids::enabled, true);

                const auto keyId = ProjectModel::getPluginSidechain (node);
                if (indexOf.count (keyId) && it->second->getBusCount (true) > 1)
                    if (auto* keyBus = it->second->getBus (true, 1);
                        keyBus != nullptr && keyBus->isEnabled())
                    {
                        slot.sidechainSourceIndex = indexOf[keyId];
                        slot.sidechainChannels = keyBus->getNumberOfChannels();
                        slot.pluginBufferChannels = juce::jlimit (
                            2, 4, juce::jmax (it->second->getTotalNumInputChannels(),
                                             it->second->getTotalNumOutputChannels()));
                    }

                const auto tag = node[ids::slot].toString();
                if (tag == pluginslot::midifx)          slot.stage = PluginStage::midifx;
                else if (tag == pluginslot::instrument) slot.stage = PluginStage::instrument;
                else if (tag == pluginslot::audiofx)    slot.stage = PluginStage::audiofx;
                else  // backfill nodes saved before slots existed
                {
                    if (it->second->isMidiEffect())
                        slot.stage = PluginStage::midifx;
                    else if (it->second->acceptsMidi() && it->second->getBusCount (true) == 0)
                        slot.stage = PluginStage::instrument;
                    else
                        slot.stage = PluginStage::audiofx;
                }

                // Instrument and effect auxiliary output buses feed ordinary
                // mixer tracks. Bus zero stays on the owner; enabled buses are
                // laid out consecutively in JUCE's process buffer, then copied
                // to a private per-slot range so multiple producers cannot mix.
                const auto nodeId = node[ids::id].toString();
                if (slot.stage == PluginStage::instrument
                    || slot.stage == PluginStage::audiofx)
                    for (const auto outputTrack : model.tracks())
                        if (ProjectModel::getTrackPluginRef (outputTrack) == nodeId)
                        {
                            const int busIndex = ProjectModel::getTrackPluginBus (outputTrack);
                            const auto destId = outputTrack[ids::id].toString();
                            if (busIndex <= 0 || ! indexOf.count (destId)
                                || busIndex >= it->second->getBusCount (false))
                                continue;
                            auto* bus = it->second->getBus (false, busIndex);
                            if (bus == nullptr || ! bus->isEnabled())
                                continue;

                            int firstChannel = 0;
                            for (int preceding = 0; preceding < busIndex; ++preceding)
                                if (auto* prior = it->second->getBus (false, preceding))
                                    firstChannel += prior->getNumberOfChannels();

                            const int channels = bus->getNumberOfChannels();
                            if (channels <= 0
                                || firstChannel + channels > PlaybackEngine::maxPluginBusChannels
                                || nextPluginAuxBufferChannel + channels
                                    > PlaybackEngine::maxPluginBusChannels)
                                continue;

                            slot.outputRoutes.push_back (
                                { indexOf[destId], firstChannel, channels,
                                  nextPluginAuxBufferChannel });
                            nextPluginAuxBufferChannel += channels;
                            slot.pluginBufferChannels = juce::jmax (
                                slot.pluginBufferChannels,
                                juce::jmin (PlaybackEngine::maxPluginBusChannels,
                                            it->second->getTotalNumOutputChannels()));
                            sendEdges.emplace_back (selfIx, indexOf[destId]);
                        }

                // Plugin-param base + additive Trim lanes for THIS node:
                // "pl_<nodeId>_<idx>" and "trim_pl_<nodeId>_<idx>".
                const auto prefix = "pl_" + node[ids::id].toString() + "_";
                std::map<int, PluginParamAuto> paramAutomation;
                if (! autoOff)
                    for (const auto lane : track.getChildWithName (ids::Automation))
                {
                    const auto ref = lane[ids::paramRef].toString();
                    const bool isTrim = ProjectModel::isTrimParamRef (ref);
                    const auto baseRef = isTrim ? ref.substring (5) : ref;
                    if (! baseRef.startsWith (prefix))
                        continue;

                    const int paramIndex =
                        baseRef.fromLastOccurrenceOf ("_", false, false).getIntValue();
                    auto [paIt, inserted] =
                        paramAutomation.try_emplace (paramIndex);
                    auto& pa = paIt->second;
                    pa.paramIndex = paramIndex;
                    const auto& params = it->second->getParameters();
                    if (inserted && paramIndex >= 0 && paramIndex < params.size())
                        pa.baseValue = params[paramIndex]->getValue();
                    if (isTrim && lane.hasProperty (ids::baseValue))
                        pa.baseValue = (float) lane[ids::baseValue];
                    for (const auto point : lane)
                    {
                        auto& points = isTrim ? pa.trimPoints : pa.points;
                        points.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                            (float) point.getProperty (ids::curve, 0.0f) });
                    }
                }
                for (auto& [paramIndex, pa] : paramAutomation)
                    if (! pa.points.empty() || ! pa.trimPoints.empty())
                        slot.paramAutos.push_back (std::move (pa));

                if (slot.stage == PluginStage::midifx)          { midiSlots.push_back (std::move (slot));  midiIds.push_back (nodeId); }
                else if (slot.stage == PluginStage::instrument) { instSlots.push_back (std::move (slot));  instIds.push_back (nodeId); }
                else                                            { audioSlots.push_back (std::move (slot)); audioIds.push_back (nodeId); }
            }
            // Concatenate in staged order, recording each node's FINAL index so
            // modulation/automation paramRefs ("pl_<nodeId>_<idx>") can resolve
            // to a plugin slot.
            std::map<juce::String, int> pluginIndexByNode;
            auto emit = [&] (std::vector<PluginSlot>& slots, std::vector<juce::String>& nodeIds)
            {
                for (size_t i = 0; i < slots.size(); ++i)
                {
                    pluginIndexByNode[nodeIds[i]] = (int) voice.plugins.size();
                    voice.plugins.push_back (std::move (slots[i]));
                }
            };
            emit (midiSlots, midiIds);
            emit (instSlots, instIds);

            emit (audioSlots, audioIds);

            // A plugin-output strip begins at its producer, so its source
            // latency is the live chain only up to and including that slot.
            int producerLatency = 0;
            for (const auto& slot : voice.plugins)
            {
                if (! slot.bypassed && slot.isValid())
                    producerLatency += slot.getLatencySamples();
                for (const auto& route : slot.outputRoutes)
                    if (route.destIndex >= 0
                        && route.destIndex < (int) pluginOutputSourceLatency.size())
                        pluginOutputSourceLatency[(size_t) route.destIndex] = producerLatency;
            }

            // Modulation sources → resolved routes for the audio thread.
            for (const auto modNode : dryTrack ? juce::ValueTree()
                                              : ProjectModel::getModulators (track))
            {
                if (! (bool) modNode.getProperty (ids::enabled, true))
                    continue;

                Modulator m;
                m.source    = dsp::trackModSourceFromString (
                    modNode.getProperty (ids::sourceType, "lfo").toString().toRawUTF8());
                m.shape     = dsp::lfoShapeFromString (modNode[ids::shape].toString().toRawUTF8());
                m.sync      = (bool)   modNode.getProperty (ids::sync, true);
                m.rateHz    = (double) modNode.getProperty (ids::rateHz, 1.0);
                m.rateBeats = (double) modNode.getProperty (ids::rateBeats, 4.0);
                m.phase     = (double) modNode.getProperty (ids::phase, 0.0);
                m.bipolar   = (bool)   modNode.getProperty (ids::bipolar, true);
                m.attackMs  = (float)  modNode.getProperty (ids::attackMs, 30.0);
                m.releaseMs = (float)  modNode.getProperty (ids::releaseMs, 250.0);
                m.sensitivityDb = (float) modNode.getProperty (ids::sensitivity, 0.0);
                m.macroValue = (float) modNode.getProperty (ids::macroValue, 0.5);
                juce::StringArray stepTokens;
                stepTokens.addTokens (modNode.getProperty (ids::stepValues,
                    "0,0.75,0.25,1,0.5,0.85,0.35,0.65").toString(), ",", {});
                for (int step = 0; step < juce::jmin (8, stepTokens.size()); ++step)
                    m.stepValues[(size_t) step] = juce::jlimit (
                        0.0f, 1.0f, stepTokens[step].getFloatValue());

                for (const auto tgt : modNode)   // Target children
                {
                    const auto ref   = tgt[ids::paramRef].toString();
                    const float depth = (float) tgt.getProperty (ids::depth, 0.0f);
                    if (ref.isEmpty() || depth == 0.0f)
                        continue;

                    ModRoute r;
                    r.depth = depth;
                    r.curve = dsp::modResponseCurveFromString (
                        tgt.getProperty (ids::curve, "linear").toString().toRawUTF8());
                    if (ref == "gainDb")        r.dest = ModRoute::Dest::trackGain;
                    else if (ref == "pan")      r.dest = ModRoute::Dest::trackPan;
                    else if (ref.startsWith ("pl_"))
                    {
                        const auto body   = ref.fromFirstOccurrenceOf ("pl_", false, false);
                        const auto nodeId = body.upToLastOccurrenceOf ("_", false, false);
                        const int  pidx   = body.fromLastOccurrenceOf ("_", false, false).getIntValue();
                        auto found = pluginIndexByNode.find (nodeId);
                        if (found == pluginIndexByNode.end())
                            continue;
                        r.dest        = ModRoute::Dest::pluginParam;
                        r.pluginIndex = found->second;
                        r.paramIndex  = pidx;
                        if (auto inst = voice.plugins[(size_t) r.pluginIndex].instance)
                        {
                            const auto& ps = inst->getParameters();
                            r.baseValue = (pidx >= 0 && pidx < ps.size()) ? ps[pidx]->getValue() : 0.0f;
                        }
                    }
                    else
                        continue;

                    m.routes.push_back (r);
                }

                if (! m.routes.empty())
                    voice.modulators.push_back (std::move (m));
            }

            for (const auto clip : track.getChildWithName (ids::Clips))
            {
                if (selfIx == exportClipFilterTrack && ! exportClipIds.empty()
                    && exportClipIds.count (clip[ids::id].toString()) == 0)
                    continue;

                // A muted clip is simply left out of the snapshot, so the audio
                // thread never has to test for it.
                if (ProjectModel::getClipMuted (clip))
                    continue;

                auto source = model.getSourceById (clip[ids::contentRef]);
                if (! source.isValid())
                    continue;

                if (source[ids::type].toString() == "midi")
                {
                    // Flatten the clip's visible slice of the Source into
                    // timeline-time note events (the audio thread never walks
                    // ValueTrees). Do the composition in BEATS first; adding
                    // seconds would drift whenever a tempo point sits between
                    // the clip start and the event.
                    const double clipStartQ = (double) clip.getProperty (ids::start, 0.0);
                    const double clipLenQ   = (double) clip.getProperty (ids::length, 0.0);
                    const double offsetQ    = (double) clip.getProperty (ids::contentOffset, 0.0);
                    const auto& tempoMap    = state->tempoMap;

                    // Content loop: a looping MIDI clip repeats its pattern for
                    // the clip's whole length. The window we read per repetition
                    // is the loop unit; without looping there is exactly one
                    // repetition covering the whole clip, so both cases share
                    // this code.
                    const double loopLenQ = (double) clip.getProperty (ids::loopLength, 0.0);
                    const double windowQ  = loopLenQ > 0.0 ? loopLenQ : clipLenQ;
                    const int    numReps  = loopLenQ > 0.0
                                                ? (int) std::ceil (clipLenQ / loopLenQ) : 1;
                    const auto patternChain = model.getDrumPatternChain (clip);

                    // Per-pad mute/solo (drum grid): silence the pads the
                    // user has muted, the same way a muted clip is simply left
                    // out of the snapshot rather than tested on the audio
                    // thread. Only meaningful for a track with a drum map.
                    auto drumMap = ProjectModel::getDrumMap (track);

                    for (int rep = 0; rep < numReps; ++rep)
                    {
                        const int variation = patternChain[
                            (size_t) (rep % (int) patternChain.size())];
                        const auto patternSource =
                            ProjectModel::getDrumVariation (source, variation);
                        const double repStartQ = clipStartQ + rep * windowQ;
                        // The last repetition can be cut short by the clip end.
                        const double repEndQ = juce::jmin (clipStartQ + clipLenQ,
                                                          repStartQ + windowQ);
                        const double repEndSec = tempoMap.toSeconds (repEndQ);

                        struct IndexedNote { ValueTree note; int sourceIndex = 0; };
                        std::vector<IndexedNote> orderedNotes;
                        int sourceIndex = 0;
                        for (const auto note : ProjectModel::getNotes (patternSource))
                            orderedNotes.push_back ({ note, sourceIndex++ });
                        std::stable_sort (orderedNotes.begin(), orderedNotes.end(),
                            [] (const IndexedNote& a, const IndexedNote& b)
                            {
                                return (double) a.note.getProperty (ids::start, 0.0)
                                     < (double) b.note.getProperty (ids::start, 0.0);
                            });

                        bool previousFired = false;
                        for (const auto& indexed : orderedNotes)
                        {
                            const auto note = indexed.note;
                            const double srcStartQ = (double) note.getProperty (ids::start, 0.0);
                            if (srcStartQ < offsetQ || srcStartQ >= offsetQ + windowQ)
                                continue;   // outside the loop window
                            if (! ProjectModel::isPadAudible (drumMap, (int) note[ids::note]))
                                continue;   // this pad is muted (or another is soloed)

                            const double evStartQ = repStartQ + (srcStartQ - offsetQ);
                            if (evStartQ >= repEndQ)
                                continue;   // this repetition is truncated before the note

                            // Conditions gate probability. Previous-note refers
                            // to the preceding audible note in chronological
                            // order on this pass; stable source order resolves
                            // ties in a chord deterministically.
                            const double prob = ProjectModel::getNoteProbability (note);
                            const bool conditionPassed = music::conditionAllows (
                                ProjectModel::getNoteCondition (note),
                                ProjectModel::getNoteConditionCycle (note), rep,
                                model.getFillMode(), previousFired);
                            const bool fired = conditionPassed && music::noteFires (
                                music::kProbabilitySeed, indexed.sourceIndex, rep, prob);
                            previousFired = fired;
                            if (! fired)
                                continue;

                            const double noteLenQ = (double) note.getProperty (ids::length, 0.0);
                            const double fullLenQ = juce::jmin (noteLenQ, repEndQ - evStartQ);
                            // Ratchet: N retriggers packed into the note's OWN
                            // length, so a ratcheted note never overruns into
                            // the next step.
                            const int ratchet = ProjectModel::getNoteRatchet (note);
                            const double subLenQ = fullLenQ / (double) ratchet;
                            for (int r = 0; r < ratchet; ++r)
                            {
                                NoteEvent ev;
                                const double subStartQ = evStartQ + r * subLenQ;
                                ev.startSeconds = tempoMap.toSeconds (subStartQ);
                                if (ev.startSeconds >= repEndSec) break;
                                ev.lengthSeconds = juce::jmax (
                                    0.01, tempoMap.secondsBetween (subStartQ,
                                                                   subStartQ + subLenQ * 0.9));
                                ev.note          = note[ids::note];
                                ev.velocity      = note[ids::velocity];
                                ev.channel       = ProjectModel::getNoteChannel (note);
                                if (mpeZone.enabled)
                                {
                                    const double noteLengthQ = juce::jmax (
                                        1.0e-9, (double) note.getProperty (ids::length, 0.0));
                                    for (const auto lane : ProjectModel::getNoteExpressions (note))
                                    {
                                        const auto ref = lane[ids::paramRef].toString();
                                        const int dimension = ref == "pitch" ? 0
                                                            : ref == "pressure" ? 1
                                                            : ref == "timbre" ? 2 : -1;
                                        if (dimension < 0) continue;
                                        for (const auto point : lane)
                                            ev.expressions.push_back ({
                                                juce::jlimit (0.0, 1.0,
                                                    (double) point.getProperty (ids::time, 0.0)
                                                        / noteLengthQ),
                                                dimension,
                                                juce::jlimit (0.0f, 1.0f,
                                                    (float) point.getProperty (ids::value, 0.0f)) });
                                    }
                                }
                                voice.notes.push_back (ev);
                            }
                        }

                        // Controllers (CC / pitch-bend / aftertouch): flatten each lane's
                        // points into timeline-time MIDI messages, window-clipped.
                        for (const auto lane : ProjectModel::getControllers (source))
                        {
                            const auto paramRef = lane[ids::paramRef].toString();
                            for (const auto& point : ProjectModel::renderControllerLane (
                                     lane, offsetQ, offsetQ + windowQ))
                            {
                                const double eventTime = tempoMap.toSeconds (
                                    repStartQ + point.quarter - offsetQ);
                                if (eventTime >= repEndSec)
                                    continue;
                                if (auto message = ProjectModel::controllerToMidi (
                                        paramRef, point.value))
                                    voice.ccEvents.push_back ({ eventTime, *message });
                            }
                        }
                    }
                    continue;
                }

                ClipVoice cv;
                const bool correctedVocal = vocal_playback::requiresRender (clip);
                cv.sample = correctedVocal ? vocalRenderCache.sampleFor (clip[ids::id].toString())
                    : samples.getIfLoaded (source[ids::id].toString());
                cv.startSeconds   = model.clipStartSeconds (clip);
                cv.lengthSeconds  = model.clipLengthSeconds (clip);
                cv.offsetSeconds  = model.clipOffsetSeconds (clip);
                cv.fadeInSeconds  = model.clipFadeInSeconds (clip);
                cv.fadeOutSeconds = model.clipFadeOutSeconds (clip);
                cv.fadeCurve      = (int) clip.getProperty (ids::fadeCurve, 1);
                cv.gain           = (float) clip.getProperty (ids::gain, 1.0f);
                cv.loopSeconds    = model.clipLoopLengthSeconds (clip);
                auto extractClipEnvelope = [&] (const juce::String& paramRef,
                                                std::vector<automation::Point>& out)
                {
                    for (const auto point : ProjectModel::getClipLane (clip, paramRef))
                        out.push_back ({ model.clipAutomationPointSeconds (clip, point),
                                         (float) point.getProperty (ids::value, 0.0f),
                                         (float) point.getProperty (ids::curve, 0.0f) });
                };
                extractClipEnvelope (ids::gainDb.toString(), cv.gainAuto);
                extractClipEnvelope (ids::pan.toString(), cv.panAuto);

                // Both playback and export consume validated worker results.
                // Pending/failed corrections never substitute uncorrected audio.
                const bool vocalRendered = correctedVocal && cv.sample != nullptr;
                if (vocalRendered)
                {
                    cv.offsetSeconds = 0.0;
                    cv.speed = 1.0;
                    cv.loopSeconds = 0.0;
                }

                // Warp uses a source-time → output-time map. Tempo ramps add
                // intermediate anchors, and user markers pin source transients
                // to their musical beats. Once baked, playback is native-rate;
                // while the background job catches up, average varispeed keeps
                // the endpoints aligned and editing responsive.
                {
                    const auto plan = warpPlanForClip (clip, source);
                    if (plan.needsWarp && ! correctedVocal)
                    {
                        const auto mode = dsp::stretchModeFromIndex (
                            ProjectModel::getClipStretchMode (clip));
                        const auto key = warpKey (source[ids::id], cv.offsetSeconds,
                                                  plan.anchors, mode);
                        if (auto it = warpCache.find (key); it != warpCache.end())
                        {
                            cv.sample        = it->second;   // selected algorithm is baked
                            cv.offsetSeconds = 0.0;          // baked buffer = clip content
                            cv.speed         = 1.0;
                        }
                        else
                        {
                            cv.speed = plan.outputSpanSeconds > 0.0
                                ? plan.sourceSpanSeconds / plan.outputSpanSeconds : 1.0;
                        }
                    }
                }

                // Offline rendering runs much faster than wall clock, so a
                // read-ahead worker cannot stay ahead of it. Materialise only
                // this clip's source window for the export snapshot (rather
                // than loading an entire multi-hour recording).
                if (exporting.load() && cv.sample != nullptr && cv.sample->isStreamed())
                {
                    const double sourceSpan = cv.loopSeconds > 0.0
                        ? cv.loopSeconds * cv.speed
                        : cv.lengthSeconds * cv.speed;
                    const auto firstSample = (juce::int64) std::floor (
                        cv.offsetSeconds * cv.sample->sampleRate);
                    const auto wanted = juce::jlimit<juce::int64> (
                        1, std::numeric_limits<int>::max(),
                        (juce::int64) std::ceil (sourceSpan * cv.sample->sampleRate) + 8);
                    cv.sample = cv.sample->makeResidentRange (firstSample, (int) wanted);
                    cv.offsetSeconds = 0.0;
                }
                else if (cv.sample != nullptr && cv.sample->isStreamed())
                {
                    // Snapshot publication is an early hint: clips trimmed into
                    // the middle of a long recording start warming before the
                    // audio callback reaches them.
                    cv.sample->requestReadAhead ((juce::int64) std::floor (
                        cv.offsetSeconds * cv.sample->sampleRate));
                }
                voice.clips.push_back (std::move (cv));
            }

            // Choke groups: pads sharing a group cut each other off, so a closed
            // hat ends the open one. Done by TRUNCATING the earlier note, which
            // needs no audio-thread state at all - the note simply already ends
            // where the next one in its group starts.
            if (auto drumMap = ProjectModel::getDrumMap (track); drumMap.isValid())
            {
                std::map<int, std::vector<size_t>> byGroup;
                for (size_t i = 0; i < voice.notes.size(); ++i)
                    if (const int g = ProjectModel::chokeGroupForNote (drumMap, voice.notes[i].note); g != 0)
                        byGroup[g].push_back (i);

                for (auto& entry : byGroup)
                {
                    auto& indices = entry.second;
                    std::sort (indices.begin(), indices.end(),
                               [&] (size_t a, size_t b)
                               { return voice.notes[a].startSeconds < voice.notes[b].startSeconds; });

                    std::vector<music::TimedSpan> spans;
                    spans.reserve (indices.size());
                    for (size_t i : indices)
                        spans.push_back ({ voice.notes[i].startSeconds, voice.notes[i].lengthSeconds });

                    music::applyChoke (spans);

                    for (size_t k = 0; k < indices.size(); ++k)
                        voice.notes[indices[k]].lengthSeconds = spans[k].length;
                }
            }

            // MPE member channels are a playback resource, not note identity.
            // Allocate after every clip/repetition has been flattened so notes
            // from overlapping clips cannot accidentally share a channel.
            if (mpeZone.enabled && ! voice.notes.empty())
            {
                std::vector<music::TimedSpan> spans;
                spans.reserve (voice.notes.size());
                for (const auto& note : voice.notes)
                    spans.push_back ({ note.startSeconds, note.lengthSeconds });
                const auto channels = music::allocateMpeChannels (spans, mpeZone);
                music::applyMpeVoiceSteals (spans, channels);
                static const juce::String dimensions[] { "pitch", "pressure", "timbre" };
                for (size_t i = 0; i < voice.notes.size(); ++i)
                {
                    auto& note = voice.notes[i];
                    note.channel = channels[i];
                    note.lengthSeconds = spans[i].length;

                    // Reset stale state before the note, then apply its curve.
                    // A final reset just before note-off makes channel reuse safe.
                    for (int d = 0; d < 3; ++d)
                    {
                        const float neutral = d == 0 ? 0.5f : (d == 2 ? 0.5f : 0.0f);
                        voice.ccEvents.push_back ({ note.startSeconds,
                            ProjectModel::noteExpressionToMidi (dimensions[d], note.channel, neutral) });
                    }
                    const double resetAt = note.startSeconds
                                         + juce::jmax (0.0, note.lengthSeconds - 1.0e-6);
                    for (const auto& expression : note.expressions)
                        voice.ccEvents.push_back ({
                            juce::jmin (resetAt, note.startSeconds
                                + expression.position * note.lengthSeconds),
                            ProjectModel::noteExpressionToMidi (
                                dimensions[expression.dimension], note.channel, expression.value) });
                    voice.ccEvents.push_back ({ resetAt,
                        ProjectModel::noteExpressionToMidi ("pitch", note.channel, 0.5f) });
                    voice.ccEvents.push_back ({ resetAt,
                        ProjectModel::noteExpressionToMidi ("pressure", note.channel, 0.0f) });
                    voice.ccEvents.push_back ({ resetAt,
                        ProjectModel::noteExpressionToMidi ("timbre", note.channel, 0.5f) });
                }
            }

            std::sort (voice.notes.begin(), voice.notes.end(),
                       [] (const NoteEvent& a, const NoteEvent& b)
                       { return a.startSeconds < b.startSeconds; });
            std::stable_sort (voice.ccEvents.begin(), voice.ccEvents.end(),
                              [] (const CcEvent& a, const CcEvent& b)
                              { return a.timeSeconds < b.timeSeconds; });

            state->tracks.push_back (std::move (voice));
        }

        // Sidechain routes are graph dependencies too: the post-fader key track
        // must be complete before the keyed insert runs. Imported/hand-edited
        // projects can bypass the model's cycle guard, so add each route only
        // if it keeps the graph acyclic; otherwise that slot falls back to its
        // internal detector for this snapshot.
        for (int target = 0; target < (int) state->tracks.size(); ++target)
            for (auto& slot : state->tracks[(size_t) target].plugins)
                if (slot.sidechainSourceIndex >= 0)
                {
                    auto candidate = sendEdges;
                    candidate.emplace_back (slot.sidechainSourceIndex, target);
                    if (routing::computeRenderOrder (outputOf, candidate).brokeCycle)
                    {
                        slot.sidechainSourceIndex = -1;
                        slot.sidechainChannels = 0;
                        slot.pluginBufferChannels = 2;
                    }
                    else
                    {
                        sendEdges = std::move (candidate);
                    }
                }

        // Upstream-first order; sends and external keys count as edges so their
        // destinations always render after every source.
        auto order = routing::computeRenderOrder (outputOf, sendEdges);
        jassert (! order.brokeCycle);   // UI prevents cycles; belt-and-braces
        state->renderOrder = std::move (order.order);
        state->renderLevels = std::move (order.levels);

        // VCAs are read, never rendered - dropping them from the order is what
        // keeps them from summing silence into the master (and from costing a
        // buffer clear per block).
        state->renderOrder.erase (
            std::remove_if (state->renderOrder.begin(), state->renderOrder.end(),
                            [&state] (int i)
                            { return i >= 0 && i < (int) state->tracks.size()
                                     && state->tracks[(size_t) i].isVca; }),
            state->renderOrder.end());
        for (auto& level : state->renderLevels)
            level.erase (std::remove_if (level.begin(), level.end(),
                                         [&state] (int i)
                                         { return i >= 0 && i < (int) state->tracks.size()
                                               && state->tracks[(size_t) i].isVca; }),
                         level.end());
        state->renderLevels.erase (
            std::remove_if (state->renderLevels.begin(), state->renderLevels.end(),
                            [] (const auto& level) { return level.empty(); }),
            state->renderLevels.end());

        // ── PDC ────────────────────────────────────────────────────────────────
        // Path latency = source/producer latency + own chain + every chain on
        // the way to master. Each SOURCE track gets delayed by (longest path −
        // its path), so plugin auxiliary outputs align with the main bus as
        // well as ordinary audio/MIDI sources. (Send paths into returns can
        // still differ by the return's own chain — known limit.)
        const int n = (int) state->tracks.size();
        std::vector<int> chainLat ((size_t) n, 0), pathLat ((size_t) n, -1);

        for (int i = 0; i < n; ++i)
        {
            for (const auto& slot : state->tracks[(size_t) i].plugins)
                if (! slot.bypassed && slot.isValid())
                    chainLat[(size_t) i] += slot.getLatencySamples();
            if (state->tracks[(size_t) i].hwInsert.enabled)
                chainLat[(size_t) i] += state->tracks[(size_t) i].hwInsert.latencySamples;
        }

        if (! isOfflineExport)
            externalMidiOutput.configurePorts (midiOutPorts);

        std::function<int (int, int)> pathOf = [&] (int i, int depth) -> int
        {
            if (depth > n) return chainLat[(size_t) i];   // cycle guard
            if (pathLat[(size_t) i] >= 0) return pathLat[(size_t) i];
            const int out = state->tracks[(size_t) i].outputIndex;
            pathLat[(size_t) i] = pluginOutputSourceLatency[(size_t) i]
                                  + chainLat[(size_t) i]
                                  + (out >= 0 && out < n ? pathOf (out, depth + 1) : 0);
            return pathLat[(size_t) i];
        };

        int maxPath = 0;
        for (int i = 0; i < n; ++i)
            maxPath = juce::jmax (maxPath, pathOf (i, 0));

        std::vector<int> baseDelay ((size_t) n, 0);
        std::vector<int> manualDelay ((size_t) n, 0);
        std::vector<bool> delaySource ((size_t) n, false);
        idx = 0;
        for (const auto track : model.tracks())
        {
            const auto kind = track[ids::kind].toString();
            // Ordinary buses/returns are pass-through stages, but a plugin
            // output strip is itself a source beginning at the producing bus.
            const bool isSource = kind == "audio" || kind == "midi"
                || ProjectModel::getTrackPluginRef (track).isNotEmpty();
            delaySource[(size_t) idx] = isSource;
            baseDelay[(size_t) idx] = isSource ? maxPath - pathLat[(size_t) idx] : 0;
            manualDelay[(size_t) idx] = isSource
                ? juce::roundToInt (ProjectModel::getTrackDelayMs (track)
                                    * (float) hostSampleRate / 1000.0f)
                : 0;
            ++idx;
        }

        // Negative track delay means "play this track earlier". A delay ring
        // cannot read the future, so plan one shared safety delay when necessary;
        // relative timing remains exact while every realtime delay stays >= 0.
        const auto delayPlan = routing::planTrackDelays (
            baseDelay, manualDelay, delaySource,
            PlaybackEngine::maxPdcSamples - hostBlockSize);
        for (int i = 0; i < n; ++i)
        {
            auto& voice = state->tracks[(size_t) i];
            voice.pdcDelaySamples = delayPlan.delaySamples[(size_t) i];
            // The post-fader resample/tap sits after the track's insert latency
            // and combined PDC/manual delay, but before downstream buses.
            voice.captureLatencySamples = delaySource[(size_t) i]
                ? pluginOutputSourceLatency[(size_t) i] + chainLat[(size_t) i]
                    + voice.pdcDelaySamples
                : 0;
        }
        // Propagate upstream post-fader latency into buses and returns in
        // topological render order so direct-tap stem exports and bus
        // resampling trim the true cumulative latency.
        std::vector<int> busInputLatency ((size_t) n, 0);
        for (int i : state->renderOrder)
        {
            if (i < 0 || i >= n)
                continue;
            auto& voice = state->tracks[(size_t) i];
            if (! delaySource[(size_t) i])
                voice.captureLatencySamples = busInputLatency[(size_t) i]
                                            + chainLat[(size_t) i]
                                            + voice.pdcDelaySamples;
            const int outLat = voice.captureLatencySamples;
            if (voice.outputIndex >= 0 && voice.outputIndex < n)
                busInputLatency[(size_t) voice.outputIndex] = juce::jmax (
                    busInputLatency[(size_t) voice.outputIndex], outLat);
            for (const auto& send : voice.sends)
                if (send.destIndex >= 0 && send.destIndex < n)
                    busInputLatency[(size_t) send.destIndex] = juce::jmax (
                        busInputLatency[(size_t) send.destIndex], outLat);
            for (const auto& slot : voice.plugins)
                for (const auto& route : slot.outputRoutes)
                    if (route.destIndex >= 0 && route.destIndex < n)
                        busInputLatency[(size_t) route.destIndex] = juce::jmax (
                            busInputLatency[(size_t) route.destIndex], outLat);
        }

        // Master fixed strip runs before freely ordered master inserts.
        for (const auto module : { ProjectModel::NativeModule::eq,
                                   ProjectModel::NativeModule::compressor,
                                   ProjectModel::NativeModule::limiter })
            if (auto processor = nativeStripProcessor (model.master(), module))
            {
                PluginSlot slot;
                slot.instance = std::move (processor);
                slot.stage = PluginStage::audiofx;
                slot.bypassed = ! ProjectModel::getNativeModuleEnabled (model.master(), module);
                addNativeParameterAutomation (
                    model, model.master(), module, *slot.instance,
                    ProjectModel::getTrackAutoMode (model.master())
                        == ProjectModel::AutoMode::off,
                    slot);
                state->masterPlugins.push_back (std::move (slot));
            }

        // Master insert chain → master plugin slots.
        for (const auto node : ProjectModel::getPlugins (model.master()))
        {
            auto it = instances.find (node[ids::id].toString());
            if (it == instances.end())
                continue;

            PluginSlot slot;
            slot.instance = it->second;
            if (const auto sandbox = sandboxRuntimes.find (node[ids::id].toString());
                sandbox != sandboxRuntimes.end()
                && sandbox->second.process != nullptr
                && sandbox->second.process->isReady()
                && juce::approximatelyEqual (sandbox->second.sampleRate,
                                             hostSampleRate)
                && sandbox->second.blockSize == hostBlockSize)
                slot.renderProxy = sandbox->second.process;
            slot.stage    = PluginStage::audiofx;   // the master hosts audio FX only
            slot.bypassed = ! (bool) node.getProperty (ids::enabled, true);

            const auto prefix = "pl_" + node[ids::id].toString() + "_";
            for (const auto lane : model.master().getChildWithName (ids::Automation))
            {
                const auto ref = lane[ids::paramRef].toString();
                if (! ref.startsWith (prefix))
                    continue;
                PluginParamAuto pa;
                pa.paramIndex = ref.fromLastOccurrenceOf ("_", false, false).getIntValue();
                for (const auto point : lane)
                    pa.points.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                          (float) point.getProperty (ids::curve, 0.0f) });
                if (! pa.points.empty())
                    slot.paramAutos.push_back (std::move (pa));
            }
            state->masterPlugins.push_back (std::move (slot));
        }

        // The Master node reuses the lane schema, but its fader is applied
        // after the master inserts. Off omits both passes; every other mode
        // publishes plain sorted points just like a track snapshot.
        if (ProjectModel::getTrackAutoMode (model.master()) != ProjectModel::AutoMode::off)
        {
            auto extractMasterLane = [&] (const String& ref,
                                          std::vector<automation::Point>& out)
            {
                for (const auto point : ProjectModel::getLane (model.master(), ref))
                    out.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                     (float) point.getProperty (ids::curve, 0.0f) });
            };
            extractMasterLane (ids::masterGainDb.toString(), state->masterGainAuto);
            extractMasterLane (ProjectModel::trimParamRef (ids::masterGainDb.toString()),
                               state->masterGainTrimAuto);
        }

        state->masterOutputLatencySamples = maxPath + delayPlan.globalAdvanceCompensation;
        for (const auto& slot : state->masterPlugins)
            if (! slot.bypassed && slot.isValid())
                state->masterOutputLatencySamples += slot.getLatencySamples();

        engine.setState (std::move (state));
        engine.setMasterGainDb (model.getMasterGainDb());
        engine.setPanLaw ((dsp::PanLaw) model.getPanLawIndex());

        // ── Launcher snapshot ────────────────────────────────────────────────
        // Same discipline as the main snapshot: samples resolved and MIDI
        // flattened HERE (relative to the slot start) so the audio thread only
        // reads plain data.
        {
            auto ls = std::make_unique<LauncherState>();
            ls->tracks.resize ((size_t) model.tracks().getNumChildren());

            for (const auto slotNode : model.clipLauncher())
            {
                auto track = model.getTrackById (slotNode[ids::trackRef].toString());
                const int t = model.tracks().indexOf (track);
                if (t < 0 || t >= (int) ls->tracks.size())
                    continue;

                auto source = model.getSourceById (slotNode[ids::contentRef].toString());
                if (! source.isValid())
                    continue;

                LauncherSlotVoice v;
                v.scene         = (int) slotNode[ids::sceneIndex];
                v.loopSeconds   = model.clipLengthSeconds (slotNode);
                v.offsetSeconds = model.clipOffsetSeconds (slotNode);
                v.gain          = (float) slotNode.getProperty (ids::gain, 1.0f);
                v.followAction  = ProjectModel::getLauncherFollowAction (slotNode);
                v.followLoops   = ProjectModel::getLauncherFollowLoops (slotNode);
                v.followChance  = (float) ProjectModel::getLauncherFollowChance (slotNode);
                v.followTarget  = ProjectModel::getLauncherFollowTarget (slotNode);

                if (source[ids::type].toString() == "midi")
                {
                    const auto zone = ProjectModel::getTrackMpeZone (track);
                    const auto launcherTempoMap = model.tempoMap();
                    const double offsetQ = (double) slotNode.getProperty (ids::contentOffset, 0.0);
                    const double slotLengthQ = juce::jmax (
                        0.0, (double) slotNode.getProperty (ids::length, 0.0));
                    const double contentLoopQ = (double) slotNode.getProperty (ids::loopLength, 0.0);
                    const double windowQ = contentLoopQ > 0.0 ? contentLoopQ : slotLengthQ;
                    const int repetitions = contentLoopQ > 0.0 && windowQ > 0.0
                        ? juce::jmax (1, (int) std::ceil (slotLengthQ / windowQ)) : 1;
                    v.conditionPassesPerLoop = repetitions;
                    const auto patternChain = model.getDrumPatternChain (slotNode);
                    const auto drumMap = ProjectModel::getDrumMap (track);
                    int conditionGroup = 0;

                    for (int rep = 0; rep < repetitions; ++rep)
                    {
                        const int variation = patternChain[
                            (size_t) (rep % (int) patternChain.size())];
                        const auto patternSource = ProjectModel::getDrumVariation (source, variation);
                        const double repStartQ = rep * windowQ;
                        const double repEndQ = juce::jmin (slotLengthQ, repStartQ + windowQ);

                        struct IndexedNote { ValueTree note; int sourceIndex = 0; };
                        std::vector<IndexedNote> orderedNotes;
                        int sourceIndex = 0;
                        for (const auto note : ProjectModel::getNotes (patternSource))
                            orderedNotes.push_back ({ note, sourceIndex++ });
                        std::stable_sort (orderedNotes.begin(), orderedNotes.end(),
                            [] (const IndexedNote& a, const IndexedNote& b)
                            {
                                return (double) a.note.getProperty (ids::start, 0.0)
                                     < (double) b.note.getProperty (ids::start, 0.0);
                            });

                        for (const auto& indexed : orderedNotes)
                        {
                            const auto note = indexed.note;
                            const double sourceStartQ = (double) note.getProperty (ids::start, 0.0);
                            if (sourceStartQ < offsetQ || sourceStartQ >= offsetQ + windowQ
                                || ! ProjectModel::isPadAudible (drumMap, (int) note[ids::note]))
                                continue;

                            const double eventStartQ = repStartQ + sourceStartQ - offsetQ;
                            if (eventStartQ >= repEndQ)
                                continue;
                            const double noteLengthQ = (double) note.getProperty (ids::length, 0.0);
                            const double fullLengthQ = juce::jmin (
                                noteLengthQ, repEndQ - eventStartQ);
                            const int ratchet = ProjectModel::getNoteRatchet (note);
                            const double subLengthQ = fullLengthQ / (double) ratchet;
                            const int noteConditionGroup = conditionGroup++;

                            for (int ratchetIndex = 0; ratchetIndex < ratchet; ++ratchetIndex)
                            {
                                const double subStartQ = eventStartQ
                                    + ratchetIndex * subLengthQ;
                                NoteEvent ev;
                                ev.startSeconds = launcherTempoMap.toSeconds (subStartQ);
                                ev.lengthSeconds = juce::jmax (
                                    0.01, launcherTempoMap.secondsBetween (
                                        subStartQ, subStartQ + subLengthQ * 0.9));
                                ev.note          = note[ids::note];
                                ev.velocity      = note[ids::velocity];
                                ev.channel       = ProjectModel::getNoteChannel (note);
                                ev.probability   = ProjectModel::getNoteProbability (note);
                                ev.condition     = ProjectModel::getNoteCondition (note);
                                ev.conditionCycle = ProjectModel::getNoteConditionCycle (note);
                                ev.sourceIndex   = indexed.sourceIndex;
                                ev.conditionGroup = noteConditionGroup;
                                ev.conditionPassOffset = rep;
                                if (zone.enabled)
                                {
                                    const double expressionLengthQ = juce::jmax (
                                        1.0e-9, noteLengthQ);
                                    for (const auto lane : ProjectModel::getNoteExpressions (note))
                                    {
                                        const auto ref = lane[ids::paramRef].toString();
                                        const int dimension = ref == "pitch" ? 0
                                                            : ref == "pressure" ? 1
                                                            : ref == "timbre" ? 2 : -1;
                                        if (dimension < 0) continue;
                                        for (const auto point : lane)
                                            ev.expressions.push_back ({
                                                juce::jlimit (0.0, 1.0,
                                                    (double) point.getProperty (ids::time, 0.0)
                                                        / expressionLengthQ),
                                                dimension,
                                                juce::jlimit (0.0f, 1.0f,
                                                    (float) point.getProperty (ids::value, 0.0f)) });
                                    }
                                }
                                v.notes.push_back (std::move (ev));
                            }
                        }

                        // Controller curves repeat with the same content window.
                        for (const auto lane : ProjectModel::getControllers (source))
                        {
                            const auto paramRef = lane[ids::paramRef].toString();
                            for (const auto& point : ProjectModel::renderControllerLane (
                                     lane, offsetQ, offsetQ + windowQ))
                            {
                                if (auto message = ProjectModel::controllerToMidi (
                                        paramRef, point.value))
                                    v.ccEvents.push_back ({ launcherTempoMap.toSeconds (
                                        repStartQ + point.quarter - offsetQ), *message });
                            }
                        }
                    }
                    if (zone.enabled && ! v.notes.empty())
                    {
                        std::vector<music::TimedSpan> spans;
                        for (const auto& note : v.notes)
                            spans.push_back ({ note.startSeconds, note.lengthSeconds });
                        const auto channels = music::allocateMpeChannels (spans, zone);
                        music::applyMpeVoiceSteals (spans, channels);
                        static const juce::String dimensions[] { "pitch", "pressure", "timbre" };
                        for (size_t i = 0; i < v.notes.size(); ++i)
                        {
                            auto& note = v.notes[i];
                            note.channel = channels[i];
                            note.lengthSeconds = spans[i].length;
                            for (int d = 0; d < 3; ++d)
                            {
                                const float neutral = d == 0 ? 0.5f : (d == 2 ? 0.5f : 0.0f);
                                v.ccEvents.push_back ({ note.startSeconds,
                                    ProjectModel::noteExpressionToMidi (
                                        dimensions[d], note.channel, neutral) });
                            }
                            const double resetAt = note.startSeconds
                                + juce::jmax (0.0, note.lengthSeconds - 1.0e-6);
                            for (const auto& expression : note.expressions)
                                v.ccEvents.push_back ({
                                    juce::jmin (resetAt, note.startSeconds
                                        + expression.position * note.lengthSeconds),
                                    ProjectModel::noteExpressionToMidi (
                                        dimensions[expression.dimension], note.channel,
                                        expression.value) });
                            v.ccEvents.push_back ({ resetAt,
                                ProjectModel::noteExpressionToMidi ("pitch", note.channel, 0.5f) });
                            v.ccEvents.push_back ({ resetAt,
                                ProjectModel::noteExpressionToMidi ("pressure", note.channel, 0.0f) });
                            v.ccEvents.push_back ({ resetAt,
                                ProjectModel::noteExpressionToMidi ("timbre", note.channel, 0.5f) });
                        }
                    }
                    std::stable_sort (v.ccEvents.begin(), v.ccEvents.end(),
                        [] (const CcEvent& a, const CcEvent& b)
                        { return a.timeSeconds < b.timeSeconds; });
                    std::sort (v.notes.begin(), v.notes.end(),
                               [] (const NoteEvent& a, const NoteEvent& b)
                               { return a.startSeconds < b.startSeconds; });
                }
                else
                {
                    v.sample = samples.getIfLoaded (source[ids::id].toString());
                    if (v.sample != nullptr && v.sample->isStreamed())
                        v.sample->requestReadAhead ((juce::int64) std::floor (
                            v.offsetSeconds * v.sample->sampleRate));
                }

                ls->tracks[(size_t) t].push_back (std::move (v));
            }

            engine.setLauncherState (std::move (ls));
        }

        updateMonitoring();
        updateStatusText();
    }

    // Input monitoring follows arm state - gated by the global setting, so
    // anyone on their interface's zero-latency direct monitor can turn the
    // software echo off.
    void MainComponent::updateMonitoring()
    {
        bool anyArmed = false;
        std::vector<PlaybackEngine::MonitorInputRoute> routes;
        int trackIndex = 0;
        for (const auto track : model.tracks())
        {
            if (track[ids::kind].toString() == "audio"
                && ProjectModel::getTrackArmed (track)
                && ProjectModel::getTrackRecordSource (track).isEmpty())
            {
                anyArmed = true;
                const int physical = ProjectModel::getTrackInputChannel (track);
                const int first = compactInputChannel (physical);
                int width = ProjectModel::getTrackInputChannels (track);
                // A one-input device gracefully resolves the legacy stereo-1/2
                // default to mono rather than making the right side silent.
                if (width == 2 && compactInputChannel (physical + 1) != first + 1)
                {
                    if (physical == 0 && ! track.hasProperty (ids::inputChannel)
                                      && ! track.hasProperty (ids::inputChannels))
                        width = 1;
                    else
                        continue;
                }
                if (first >= 0)
                    routes.push_back ({ first, width, trackIndex });
            }
            ++trackIndex;
        }

        engine.setMonitorInputRoutes (routes);
        engine.setLowLatencyMonitoring (settings.getLowLatencyMonitoring());

        // Auto-input: rolling-and-not-recording means listen to TAPE, so the
        // punch you are about to make can be rehearsed against what is already
        // there. Recording or stopped means listen to the input - which is why
        // this has to follow the TRANSPORT, not just the model.
        const bool hearTape = settings.getAutoInput()
                           && engine.isPlaying() && ! engine.isRecording();

        engine.setMonitoring (! exporting.load() && anyArmed
                              && settings.getMonitorEnabled() && ! hearTape);
    }

    std::vector<MixerView::InputChannelInfo> MainComponent::activeInputChannels() const
    {
        std::vector<MixerView::InputChannelInfo> result;
        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
            return result;

        const auto names  = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        for (int physical = 0; physical < names.size(); ++physical)
            if (active[physical]
                && result.size() < (size_t) PlaybackEngine::maxRecordInputChannels)
                result.push_back ({ physical, names[physical] });
        return result;
    }

    int MainComponent::compactInputChannel (int physicalChannel) const
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr || physicalChannel < 0)
            return -1;
        const int compact = outputrouting::compactChannelOffset (
            device->getActiveInputChannels(), physicalChannel);
        return compact < PlaybackEngine::maxRecordInputChannels ? compact : -1;
    }

    MainComponent::WarpPlan MainComponent::warpPlanForClip (
        const juce::ValueTree& clip, const juce::ValueTree& source) const
    {
        WarpPlan plan;
        const auto modelMap = model.clipWarpMap (clip, source);
        plan.sourceSpanSeconds = modelMap.sourceSpanSeconds;
        plan.outputSpanSeconds = modelMap.outputSpanSeconds;
        plan.needsWarp = modelMap.needsWarp;
        plan.anchors.reserve (modelMap.points.size());
        for (const auto& point : modelMap.points)
            plan.anchors.push_back ({ point.sourceSeconds, point.outputSeconds });
        return plan;
    }

    juce::String MainComponent::warpKey (const juce::String& sourceId, double offsetSec,
                                         const std::vector<dsp::WarpAnchor>& anchors,
                                         dsp::StretchMode mode)
    {
        // Quantise the doubles so the bake and the snapshot lookup agree.
        juce::String key = sourceId + "|" + juce::String (offsetSec, 4)
                         + "|" + juce::String ((int) mode);
        for (const auto& anchor : anchors)
            key += "|" + juce::String (anchor.sourceSeconds, 5)
                 + ":" + juce::String (anchor.outputSeconds, 5);
        return key;
    }

    // Same warp math as gatherWarpRequests, for ONE clip, without loading the
    // sample — so the timeline can badge each clip cheaply from paint().
    MainComponent::WarpStatus MainComponent::warpStatusForClip (const juce::ValueTree& clip)
    {
        auto source = model.getSourceById (clip[ids::contentRef]);
        if (! source.isValid() || source[ids::type].toString() != "audio")
            return WarpStatus::none;

        const auto plan = warpPlanForClip (clip, source);
        if (! plan.needsWarp)
            return WarpStatus::none;                         // not warping

        const double offset  = model.clipOffsetSeconds (clip);
        const auto mode = dsp::stretchModeFromIndex (ProjectModel::getClipStretchMode (clip));
        const auto key = warpKey (source[ids::id], offset, plan.anchors, mode);
        return warpCache.count (key) ? WarpStatus::baked : WarpStatus::live;
    }

    // Message thread: collect the spans that need baking at the current tempo.
    // Reads the model + loads samples (both message-thread only); the heavy
    // stretch then happens on the gathered (immutable) data off-thread.
    std::vector<MainComponent::WarpRequest> MainComponent::gatherWarpRequests()
    {
        std::vector<WarpRequest> out;
        for (const auto track : model.tracks())
        {
            if (track[ids::kind].toString() != "audio")
                continue;

            for (const auto clip : track.getChildWithName (ids::Clips))
            {
                auto source = model.getSourceById (clip[ids::contentRef]);
                if (! source.isValid() || source[ids::type].toString() != "audio")
                    continue;

                const auto plan = warpPlanForClip (clip, source);
                if (! plan.needsWarp)
                    continue;

                auto sample = samples.getIfLoaded (source[ids::id].toString());
                if (sample == nullptr || sample->sampleRate <= 0.0)
                    continue;

                const double srcRate = sample->sampleRate;
                const double offset  = model.clipOffsetSeconds (clip);          // source secs

                WarpRequest r;
                r.mode      = dsp::stretchModeFromIndex (ProjectModel::getClipStretchMode (clip));
                r.key       = warpKey (source[ids::id], offset, plan.anchors, r.mode);
                r.source    = sample;
                r.startSamp = (int) std::llround (offset  * srcRate);
                r.spanSamp  = (int) std::llround (plan.sourceSpanSeconds * srcRate);
                r.srcRate   = srcRate;
                r.anchors   = plan.anchors;
                if (r.spanSamp > 0)
                    out.push_back (std::move (r));
            }
        }
        return out;
    }

    // Any thread: pure DSP on the gathered (immutable, shared_ptr-held) data.
    std::map<juce::String, std::shared_ptr<const LoadedSample>>
        MainComponent::bakeRequests (const std::vector<WarpRequest>& reqs)
    {
        std::map<juce::String, std::shared_ptr<const LoadedSample>> out;
        for (const auto& r : reqs)
        {
            if (out.count (r.key))
                continue;                                         // a clone already baked it

            // Copy the clip's source span (zero-padded if it runs past the file).
            auto span = r.source->readRange (r.startSamp, r.spanSamp);

            auto baked = std::make_shared<LoadedSample>();
            baked->buffer        = dsp::renderTimeMap (span, r.srcRate, r.anchors, r.mode);
            baked->sampleRate    = r.srcRate;
            baked->lengthSeconds = baked->buffer.getNumSamples() / r.srcRate;
            out[r.key] = std::move (baked);
        }
        return out;
    }

    // Synchronous — used right before an offline export (already a blocking,
    // modal operation, so the UI freeze doesn't matter there).
    bool MainComponent::bakeWarpedClips()
    {
        preloadProjectAudio ("Preparing export audio");
        for (const auto source : model.sources())
        {
            if (source[ids::type].toString() != "audio")
                continue;
            const auto sourceId = source[ids::id].toString();
            const File file (source[ids::file].toString());
            if (file.existsAsFile() && ! samples.isLoaded (sourceId))
            {
                statusLabel.setText (
                    "Audio could not be prepared or was cancelled; no export was started.",
                    dontSendNotification);
                return false;
            }
        }
        warpCache = bakeRequests (gatherWarpRequests());
        return true;
    }

    // Asynchronous — used when the tempo settles. Stretch on the pool while
    // playback keeps running on repitch, then swap the cache in on the message
    // thread. A generation counter discards a bake a newer tempo superseded.
    void MainComponent::startWarpBake()
    {
        auto requests = gatherWarpRequests();
        const int gen = ++(*warpGen);

        if (requests.empty())   // nothing to warp (e.g. back at the original tempo)
        {
            warpCache.clear();
            rebuildEngineState();
            timeline.repaint();   // clear any warp badges
            return;
        }

        auto gone = warpGen;                                   // outlives `this`
        juce::Component::SafePointer<MainComponent> safe (this);
        warpPool.removeAllJobs (false, 0);                     // drop superseded queue
        warpPool.addJob ([gen, gone, safe, requests]
        {
            if (gen != gone->load())
                return;                                        // already superseded
            auto results = std::make_shared<
                std::map<juce::String, std::shared_ptr<const LoadedSample>>> (bakeRequests (requests));

            juce::MessageManager::callAsync ([safe, gen, gone, results]
            {
                if (safe == nullptr || gen != gone->load())
                    return;                                    // window gone, or newer tempo won
                safe->warpCache = std::move (*results);
                safe->rebuildEngineState();
                safe->timeline.repaint();   // flip warp badges to "baked"
            });
        });
    }

    void MainComponent::detectTempoFromClip (ValueTree clip)
    {
        auto source = model.getSourceById (clip[ids::contentRef]);
        if (! clip.isValid() || ! source.isValid()
            || source[ids::type].toString() != "audio")
            return;

        auto sample = loadSampleWithProgress (
            source[ids::id].toString(), File (source[ids::file].toString()),
            "Preparing tempo detection");
        if (sample == nullptr || sample->sampleRate <= 0.0)
        {
            statusLabel.setText ("Tempo detection could not load that audio source.",
                                 dontSendNotification);
            return;
        }

        const double offset = model.clipOffsetSeconds (clip);
        double sourceSpan = model.clipWarpMap (clip, source).sourceSpanSeconds;
        if (const double loopQ = clip.getProperty (ids::loopLength, 0.0); loopQ > 0.0)
        {
            const double fallback = clip.getProperty (ids::originalBpm, model.getBpm());
            const double beat0 = ProjectModel::sourceBeatAtTime (source, offset, fallback);
            sourceSpan = ProjectModel::sourceTimeAtBeat (
                source, beat0 + loopQ / ProjectModel::getClipStretchRatio (clip), fallback) - offset;
        }

        const auto firstSample = (juce::int64) std::llround (offset * sample->sampleRate);
        const auto available = std::max<juce::int64> (0, sample->getNumSamples() - firstSample);
        const auto wanted = std::min<juce::int64> (
            available, (juce::int64) std::llround (
                juce::jmin (120.0, sourceSpan) * sample->sampleRate));
        if (wanted < (juce::int64) (sample->sampleRate * 1.5))
        {
            statusLabel.setText ("Tempo detection needs at least 1.5 seconds of audio.",
                                 dontSendNotification);
            return;
        }

        const String clipId = clip[ids::id].toString();
        const String sourceId = source[ids::id].toString();
        const double analysedSeconds = (double) wanted / sample->sampleRate;
        statusLabel.setText ("Analysing " + clip[ids::name].toString() + " for tempo...",
                             dontSendNotification);

        tempoAnalysisPool.removeAllJobs (false, 0);
        auto safe = Component::SafePointer<MainComponent> (this);
        tempoAnalysisPool.addJob ([safe, sample, firstSample, wanted, analysedSeconds,
                                   clipId, sourceId]
        {
            auto audio = sample->readRange (firstSample, (int) wanted);
            auto estimate = dsp::detectTempo (audio, sample->sampleRate);
            const auto lengthGuess = audioedit::guessTempoFromLength (analysedSeconds);

            // A grid-cut loop length is an excellent octave disambiguator. It
            // only wins when signal analysis agrees up to half/double time.
            if (lengthGuess.isConfident && lengthGuess.bpm > 0.0)
            {
                if (! estimate.isValid())
                {
                    estimate.bpm = lengthGuess.bpm;
                    estimate.confidence = 0.45f;
                }
                else
                {
                    const double octaves = std::log2 (estimate.bpm / lengthGuess.bpm);
                    if (std::abs (octaves - std::round (octaves)) < 0.06)
                    {
                        estimate.bpm = lengthGuess.bpm;
                        estimate.confidence = juce::jmax (estimate.confidence, 0.72f);
                    }
                }
            }

            MessageManager::callAsync ([safe, estimate, clipId, sourceId]
            {
                if (safe == nullptr) return;

                ValueTree liveClip;
                for (const auto track : safe->model.tracks())
                    for (const auto candidate : track.getChildWithName (ids::Clips))
                        if (candidate[ids::id].toString() == clipId)
                            liveClip = candidate;
                auto liveSource = safe->model.getSourceById (sourceId);
                if (! liveClip.isValid() || ! liveSource.isValid())
                    return;

                if (! estimate.isValid())
                {
                    safe->statusLabel.setText (
                        "No reliable tempo found. Try a longer rhythmic clip or use Tap tempo.",
                        dontSendNotification);
                    return;
                }

                const String confidence = estimate.confidence >= 0.55f ? "High"
                                        : estimate.confidence >= 0.25f ? "Medium" : "Low";
                auto* window = new AlertWindow (
                    "Tempo from audio",
                    "Detected rhythmic tempo (" + confidence + " confidence, "
                        + String (estimate.onsetCount) + " onsets).\n\n"
                          "The BPM remains editable for half/double-time material. "
                          "Tag clip only syncs this Source and all linked clips; "
                          "Set project also places a tempo change at this clip's start.",
                    MessageBoxIconType::InfoIcon);
                window->addTextEditor ("bpm", String (estimate.bpm, 2), "BPM");
                window->addButton ("Set project + clip", 1, KeyPress (KeyPress::returnKey));
                window->addButton ("Tag clip only", 2);
                window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                window->enterModalState (true, ModalCallbackFunction::create (
                    [safe, window, clipId, sourceId] (int result)
                    {
                        if (safe == nullptr) { delete window; return; }
                        const auto bpmText = window->getTextEditor ("bpm")->getText().trim();
                        const double bpm = bpmText.getDoubleValue();
                        delete window;
                        if (result == 0) return;
                        if (bpmText.isEmpty() || ! std::isfinite (bpm)
                            || bpm < 20.0 || bpm > 300.0)
                        {
                            safe->statusLabel.setText (
                                "Tempo must be a number between 20 and 300 BPM.",
                                dontSendNotification);
                            return;
                        }

                        ValueTree targetClip;
                        for (const auto track : safe->model.tracks())
                            for (const auto candidate : track.getChildWithName (ids::Clips))
                                if (candidate[ids::id].toString() == clipId)
                                    targetClip = candidate;
                        auto targetSource = safe->model.getSourceById (sourceId);
                        if (! targetClip.isValid() || ! targetSource.isValid()) return;

                        safe->model.undo.beginNewTransaction ("Tempo from audio");
                        safe->model.setAudioSourceTempo (targetSource, bpm);
                        if (result == 1)
                            safe->model.addTempoPoint (
                                (double) targetClip.getProperty (ids::start, 0.0),
                                bpm, false, false);

                        safe->warpBakePending = true;
                        safe->lastTempoEditMs = Time::getMillisecondCounter();
                        safe->statusLabel.setText (
                            result == 1
                                ? "Set project and audio source tempo to " + String (bpm, 2) + " BPM."
                                : "Tagged audio source at " + String (bpm, 2) + " BPM.",
                            dontSendNotification);
                    }), false);
            });
        });
    }

    // ── UI refresh ──────────────────────────────────────────────────────────────
    // Retrospective capture: notes are ALWAYS remembered (lock-free push here,
    // drained by the UI timer into a rolling window), so the take you played
    // while not recording is still there afterwards. Wall clock, not playhead:
    // the playhead is frozen while the transport is stopped.
    void MainComponent::pushRetroEvent (const juce::MidiMessage& m)
    {
        // MidiKeyboardState can call us from hardware MIDI and the message
        // thread. AbstractFifo permits one producer, so serialize its tiny
        // reservation/copy/commit section.
        const juce::SpinLock::ScopedLockType writerLock (retroWriterLock);
        int s1, n1, s2, n2;
        retroFifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 > 0)
        {
            retroRing[(size_t) s1] = { juce::Time::getMillisecondCounterHiRes() * 0.001, m };
            retroFifo.finishedWrite (1);
        }
        else
            retroOverflowed.store (true, std::memory_order_relaxed);
    }

    int MainComponent::drainRetrospectiveEvents()
    {
        int s1, n1, s2, n2;
        retroFifo.prepareToRead (retroFifo.getNumReady(), s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) retroBuffer.push_back (retroRing[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) retroBuffer.push_back (retroRing[(size_t) (s2 + i)]);
        const int drained = n1 + n2;
        retroFifo.finishedRead (drained);

        // Step record eats the same stream on the message thread, but only
        // while stopped. Letting Step and realtime recording consume one event
        // creates duplicate notes at two unrelated positions. Clear any held
        // chord when transport takes ownership so a skipped note-off cannot
        // wedge the next stopped Step chord.
        if (editor.stepRecordActive())
        {
            if (engine.isPlaying() || engine.isRecording())
                editor.cancelStepRecordChord();
            else if (drained > 0)
                for (auto it = retroBuffer.end() - drained; it != retroBuffer.end(); ++it)
                    editor.stepRecordEvent (it->msg);
        }

        const double cutoff = juce::Time::getMillisecondCounterHiRes() * 0.001
                              - retroWindowSeconds;
        while (! retroBuffer.empty() && retroBuffer.front().time < cutoff)
            retroBuffer.pop_front();
        return drained;
    }

    void MainComponent::captureRetrospective()
    {
        // The UI timer drains at 30 Hz. Pull the tail synchronously so pressing
        // Capture immediately after a performance cannot omit its newest notes.
        drainRetrospectiveEvents();
        const bool overflowed = retroOverflowed.exchange (false, std::memory_order_acq_rel);
        if (retroBuffer.empty())
        {
            statusLabel.setText (overflowed
                                     ? "Nothing complete to capture - retrospective MIDI input overflowed."
                                     : "Nothing to capture - play some notes first.",
                                 dontSendNotification);
            return;
        }

        // Use the live recorder's pairing rules here too: channel ownership,
        // same-key retriggers and still-held notes must not change depending on
        // whether Rec was armed at performance time.
        const double bufEnd = retroBuffer.back().time;
        const auto take = midi_take::build (
            retroBuffer.begin(), retroBuffer.end(), retroBuffer.front().time, bufEnd);

        if (take.notes.empty())
        {
            statusLabel.setText ("Nothing to capture - play some notes first.",
                                 dontSendNotification);
            return;
        }

        // Anchor at the FIRST NOTE, not the window start - the capture should
        // begin where the playing began, without a minute of leading silence.
        double first = take.notes.front().start;
        for (const auto& note : take.notes)
            first = juce::jmin (first, note.start);

        // Land on the live target track (the edited clip's track, else the
        // selected MIDI track), or the first MIDI track as a last resort.
        int trackIndex = computeLiveTargetTrack();
        if (trackIndex < 0)
            for (int i = 0; i < model.tracks().getNumChildren(); ++i)
                if (model.tracks().getChild (i)[ids::kind].toString() == "midi")
                    { trackIndex = i; break; }
        auto track = model.tracks().getChild (trackIndex);
        if (! track.isValid())
        {
            statusLabel.setText ("Capture needs a MIDI track.", dontSendNotification);
            return;
        }

        model.undo.beginNewTransaction ("Capture MIDI");
        const auto sourceId = model.addMidiSource();
        auto source = model.getSourceById (sourceId);
        double lastEnd = 0.0;
        for (const auto& note : take.notes)
        {
            model.setNoteChannel (model.addNote (
                source, note.note, note.start - first, note.length, note.velocity),
                note.channel);
            lastEnd = juce::jmax (lastEnd,
                                  note.start - first + note.length);
        }
        model.addClip (track, sourceId, engine.getPlayheadSeconds(),
                       juce::jmax (lastEnd, 0.5), "Captured MIDI");

        retroBuffer.clear();   // captured = consumed; the next capture is fresh
        statusLabel.setText ("Captured " + juce::String ((int) take.notes.size())
                                 + " note(s) to " + track[ids::name].toString() + "."
                                 + (overflowed
                                        ? " Warning: MIDI input overflowed; inspect this take."
                                        : ""),
                             dontSendNotification);
    }

    void MainComponent::timerCallback()
    {
        if (! exporting.load() && ! engine.isRealtimeBounceCapturing() && ! vocalRenderCache.suspended)
        {
            if (vocalRenderCache.poll (model)) rebuildEngineState();
            const auto message = vocalRenderCache.status();
            if (message != lastVocalRenderStatus)
            {
                if (message.isNotEmpty()) statusLabel.setText (message, dontSendNotification);
                else if (lastVocalRenderStatus.isNotEmpty()) updateStatusText();
                lastVocalRenderStatus = message;
            }
        }
        // Live-MIDI FIFO dropped events (sustained flood / stalled audio) —
        // surface it instead of silently losing notes.
        if (engine.hadLiveOverflow())
            statusLabel.setText ("Warning: MIDI overload - some live notes were dropped.",
                                 dontSendNotification);

        // System realtime messages arrived on a MIDI callback thread. Tempo-map
        // writes, SPP conversion and recording finalisation belong here.
        drainMidiClockInput();
        drainAbletonLink();
        drainControlSurfaceEvents();
        drainMidiControlMappings();

        // CLAP may change audio/note ports only while deactivated. The adapter
        // has already reconciled its JUCE buses and is deliberately emitting
        // silence here; publish a matching engine snapshot (and replace any
        // worker whose launch-time routing is now stale) before resuming it.
        std::vector<ClapHostChangeSource*> clapSourcesToResume;
        std::set<String> clapNodesWithChanges;
        for (auto& [nodeId, instance] : instances)
            if (auto* source = dynamic_cast<ClapHostChangeSource*> (instance.get()))
                if (source->consumeClapHostChanges() != 0)
                {
                    clapNodesWithChanges.insert (nodeId);
                    clapSourcesToResume.push_back (source);
                }
        for (const auto& [nodeId, runtime] : sandboxRuntimes)
            if (runtime.process != nullptr
                && runtime.process->getClapHostChangeSequence() != 0)
                clapNodesWithChanges.insert (nodeId);

        if (! clapNodesWithChanges.empty())
        {
            for (const auto& nodeId : clapNodesWithChanges)
            {
                pluginWindows.erase (nodeId);
                sandboxRuntimes.erase (nodeId);
            }
            rebuildEngineState();
            for (auto* source : clapSourcesToResume)
                if (source != nullptr)
                {
                    if (auto* processor = dynamic_cast<AudioPluginInstance*> (source))
                    {
                        const ScopedProcessingSuspension suspended (*processor);
                        processor->prepareToPlay (hostSampleRate, hostBlockSize);
                    }
                    source->resumeAfterClapHostChanges();
                }
            statusLabel.setText (
                String ((int) clapNodesWithChanges.size())
                    + (clapNodesWithChanges.size() == 1
                        ? " CLAP routing change applied." : " CLAP routing changes applied."),
                dontSendNotification);
        }

        // Plugin callbacks only publish atomics. ValueTree writes happen here
        // on the message thread, at the same 30 Hz thinning cadence as mixer
        // fader rides.
        drainPluginParameterAutomation();

        // Retrospective buffer: drain the FIFO and keep a rolling window.
        drainRetrospectiveEvents();

        // Autosave: snapshot dirty work every few minutes (crash protection).
        if (projectDirty
            && juce::Time::getMillisecondCounter() - lastAutosaveMs > autosaveIntervalMs)
            doAutosave();

        // External-edit round-trip: check watched files ~once a second.
        if (++externalPollCounter >= 30)
        {
            externalPollCounter = 0;
            if (! externalEdits.empty())
                pollExternalEdits();
        }

        const double t = engine.getPlayheadSeconds();
        timeline.setPlayheadSeconds (t);
        editor.setPlayheadSeconds (engine.isPlaying() ? t : -1.0);   // piano-roll playhead
        transportBar.setSampleRate (engine.getSampleRate());
        transportBar.setTimeSeconds (t);
        const auto tempo = model.tempoMap();
        const double q = tempo.toQuarters (t);
        const auto meter = model.timeSignatureMap();
        // The playhead sits on whole samples, so a position snapped exactly to
        // a grid line usually lands a fraction of a sample before it, and the
        // truncating readout then showed "21.1.999" for 21.2.000. Read the
        // display one sample later; nothing moves by more than that sample.
        const double sampleRate = juce::jmax (1.0, engine.getSampleRate());
        const double oneSampleQ = tempo.bpmAtQuarter (q) / 60.0 / sampleRate;
        const auto bb = meter.toBarBeatAtQuarter (q + oneSampleQ);
        transportBar.setBarsBeats (bb.bar, bb.beat, bb.tick);
        const double currentBpm = tempo.bpmAtQuarter (q);
        linkProjectBpm.store (currentBpm, std::memory_order_relaxed);
        transportBar.setBpm (currentBpm);
        midiClockOutput.updateTransport (engine.isPlaying(), engine.isRecording(), t, q, currentBpm);
        const auto currentSig = meter.atQuarter (q);
        linkQuantum.store (currentSig.num * 4.0 / currentSig.den,
                           std::memory_order_relaxed);
        transportBar.setTimeSig (currentSig.num, currentSig.den);
        transportBar.setLooping (timeline.isLooping());
        transportBar.setPlaying (engine.isPlaying());
        transportBar.setRecording (engine.isRecording());
        sendControlSurfaceFeedback();
        timeline.setRecordSpan (engine.isRecording(), engine.getRecordStartSeconds());
        if (settings.getAutoInput())
            updateMonitoring();   // the transport just moved; the source may flip
        transportBar.setMasterLevels (engine.getMasterPeakL(), engine.getMasterPeakR());
        transportBar.refreshHistory();   // undo / redo follow the history as it moves
        // Someone who starts working has made their choice: the first-run
        // cards step out of the way.
        if (startCards != nullptr && (projectDirty || projectFile.existsAsFile()))
            dismissStartCards (false);
        refreshSelectionBar();           // and the selection bar follows the selection
        transportBar.setEngineLoad (juce::jmax (engine.getCpuLoad(),
                                               (float) deviceManager.getCpuUsage()),
                                    engine.getOverrunCount(),
                                    engine.getDiskDropoutCount(),
                                    engine.getDiskProtectionLevel());
        // Linux: the device thread, the engine's workers and the sound
        // server's client thread get realtime scheduling from RealtimeKit where
        // the kernel refused it, and get it back when a desktop scheduler
        // service resets it (core/LinuxRealtime.h). The requests are bus round
        // trips, so they are made here and never on the audio thread.
        audioThreadKeeper.tick();
        engine.maintainRealtimeWorkers();
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            String details = deviceManager.getCurrentAudioDeviceType()
                + " / " + device->getName()
                + "\n" + String (device->getCurrentSampleRate(), 0) + " Hz / "
                + String (device->getCurrentBufferSizeSamples()) + " samples"
                + " / device xruns: " + String (deviceManager.getXRunCount());
            details << "\nGraph rendering: "
                    << (engine.isMulticoreRenderingEnabled()
                            && engine.getRenderWorkerCount() > 0 ? "multicore" : "serial")
                    << "; plugin isolation: "
                    << (settings.getRuntimePluginSandboxEnabled() ? "enabled" : "disabled");
           #if JUCE_LINUX
            details << "\nAudio thread priority: " << audioThreadKeeper.describe();
           #endif
            transportBar.setAudioDeviceDetails (details);
        }
        else
            transportBar.setAudioDeviceDetails ("No audio device open.");
        mixer.updateMeters (engine);

        // Session ownership: light the "Back to Arrangement" button while any
        // Dumpster clip is playing (that track's timeline is currently muted).
        bool sessionActive = false;
        const int nSess = juce::jmin (model.tracks().getNumChildren(), PlaybackEngine::maxTracks);
        for (int st = 0; st < nSess && ! sessionActive; ++st)
            if (engine.getLauncherPlaying (st) >= 0)
                sessionActive = true;
        transportBar.setSessionActive (sessionActive);

        // Keep the Track Inspector pointed at the selected track. Polling (vs a
        // selection callback) covers every source — timeline click, mixer, undo —
        // and the id-debounce inside setTrack makes it a no-op when unchanged.
        syncInspectorToSelection();
        if (inspectorOpen)
        {
            const int selIdx = timeline.getSelectedTrackIndex();
            auto selected = model.tracks().getChild (selIdx);
            inspector.setLevel (selected.isValid() ? engine.getTrackPeak (selIdx) : 0.0f);
        }

        // Launcher capture: watch for playing-scene transitions (the engine only
        // switches on bar boundaries, so snapping the observed time to the bar
        // grid recovers the exact musical time).
        if (launcherCaptureArmed)
        {
            const double nowQ = tempo.toQuarters (engine.getPlayheadSeconds());
            const double before = meter.barStartAtOrBefore (nowQ);
            const double after = meter.nextBarAtOrAfter (nowQ + 1.0e-8);
            const double nowBar = tempo.toSeconds (
                nowQ - before <= after - nowQ ? before : after);
            const int n = juce::jmin (model.tracks().getNumChildren(),
                                      PlaybackEngine::maxTracks);
            for (int t2 = 0; t2 < n; ++t2)
            {
                const int cur = engine.getLauncherPlaying (t2);
                if (cur == capPrev[(size_t) t2])
                    continue;
                if (capPrev[(size_t) t2] >= 0)   // something just stopped/switched
                    capEvents.push_back ({ t2, capPrev[(size_t) t2],
                                           capStart[(size_t) t2], nowBar });
                if (cur >= 0)
                    capStart[(size_t) t2] = nowBar;
                capPrev[(size_t) t2] = cur;
            }

            // Live feedback: how much of the performance is in the log so far
            // (open launches count too — they close on disarm/stop).
            int open = 0;
            for (int t2 = 0; t2 < n; ++t2)
                if (capPrev[(size_t) t2] >= 0) ++open;
            const int total = (int) capEvents.size() + open;
            if (total != capShownCount)
            {
                capShownCount = total;
                statusLabel.setText ("Capturing - " + juce::String (total)
                                         + " event(s) so far...",
                                     dontSendNotification);
            }
        }

        // Launcher cell indicators (playing/queued/loop position).
        if (launcher.isVisible())
        {
            int   lp[PlaybackEngine::maxTracks];
            int   lq[PlaybackEngine::maxTracks];
            float lo[PlaybackEngine::maxTracks];
            const int n = juce::jmin (model.tracks().getNumChildren(),
                                      PlaybackEngine::maxTracks);
            for (int launcherTrack = 0; launcherTrack < n; ++launcherTrack)
            {
                lp[launcherTrack] = engine.getLauncherPlaying (launcherTrack);
                lq[launcherTrack] = engine.getLauncherQueued (launcherTrack);
                lo[launcherTrack] = engine.getLauncherPos01 (launcherTrack);
            }
            launcher.updateFromEngine (lp, lq, lo, n);
        }

        drainRecording();           // FIFO → WAV file, off the audio thread
        if (engine.isRecording()
            && std::any_of (audioTakeTargets.begin(), audioTakeTargets.end(),
                            [] (const auto& target) { return target->recorder.hasError(); }))
        {
            stopRecordingAndPlaceTake();
            engine.stop();
            publishAbletonLinkTransport();
        }
        engine.setLiveTargetTrack (computeLiveTargetTrack());
        engine.collectGarbage();    // free retired snapshots (message thread)

        // Tempo settled? Bake the selected warp mode and swap it in. Debounced
        // so a BPM drag stays on the cheap repitch until the user lets go.
        if (warpBakePending
            && juce::Time::getMillisecondCounter() - lastTempoEditMs > 350)
        {
            warpBakePending = false;
            startWarpBake();   // bakes on a background thread; playback stays on repitch
        }
    }

    // Arm: reset the log and start watching. Disarm: close any still-playing
    // events at the current bar and materialize everything as linked clips —
    // one clip per loop cycle (the simplest correct form), one undo step.
    void MainComponent::toggleLauncherCapture()
    {
        if (! launcherCaptureArmed)
        {
            launcherCaptureArmed = true;
            capEvents.clear();
            capPrev.fill (-1);
            capStart.fill (0.0);
            capShownCount = -1;
            launcher.setCaptureArmed (true);
            statusLabel.setText ("Capture armed - launches will be recorded into the arrangement.",
                                 dontSendNotification);
            return;
        }

        launcherCaptureArmed = false;
        launcher.setCaptureArmed (false);

        // Close open events at the current bar.
        const auto tempo = model.tempoMap();
        const auto meter = model.timeSignatureMap();
        const double nowQ = tempo.toQuarters (engine.getPlayheadSeconds());
        const double before = meter.barStartAtOrBefore (nowQ);
        const double after = meter.nextBarAtOrAfter (nowQ + 1.0e-8);
        const double nowBar = tempo.toSeconds (
            nowQ - before <= after - nowQ ? before : after);
        for (int t = 0; t < PlaybackEngine::maxTracks; ++t)
            if (capPrev[(size_t) t] >= 0)
                capEvents.push_back ({ t, capPrev[(size_t) t], capStart[(size_t) t], nowBar });
        capPrev.fill (-1);

        if (capEvents.empty())
        {
            updateStatusText();
            return;
        }

        model.undo.beginNewTransaction ("Capture performance");
        int placed = 0;
        for (const auto& ev : capEvents)
        {
            auto track = model.tracks().getChild (ev.trackIdx);
            if (! track.isValid())
                continue;
            auto slot = model.launcherSlotAt (track[ids::id].toString(), ev.scene);
            if (! slot.isValid())
                continue;   // slot removed since it played — skip
            const double loop = model.clipLengthSeconds (slot);
            if (loop <= 0.0)
                continue;

            // One linked clip per loop cycle across the event's span.
            int guard = 0;
            for (double p = ev.start; p + 1.0e-6 < ev.end && guard < 512; p += loop, ++guard)
                model.placeLauncherSlot (slot, track, p, true);
            placed += guard;
        }
        capEvents.clear();

        statusLabel.setText ("Captured " + juce::String (placed) + " clip(s) into the arrangement.",
                             dontSendNotification);
        Component::SafePointer<MainComponent> safe (this);
        Timer::callAfterDelay (3000, [safe] { if (safe != nullptr) safe->updateStatusText(); });
    }

    void MainComponent::maybeAutoScanPlugins()
    {
        if (settings.getHasScannedPlugins())
            return;   // already done once — respect the user's choice not to rescan

        // If a previous version already populated the list, just mark it done.
        if (pluginHost.getKnownPlugins().getNumTypes() == 0)
        {
            statusLabel.setText (juce::String::fromUTF8 ("Scanning for plugins (first run)…"), dontSendNotification);
            pluginHost.scanWithProgress();
        }
        settings.setHasScannedPlugins (true);

        const int n = pluginHost.getKnownPlugins().getNumTypes();
        statusLabel.setText ("Found " + String (n) + " plugin(s). Add them from a track's FX button.",
                             dontSendNotification);
    }

    // ── Recording ───────────────────────────────────────────────────────────────
    void MainComponent::toggleRecord()
    {
        if (engine.isRecording())
        {
            stopRecordingAndPlaceTake();
            return;
        }

        // What's armed decides what gets recorded: audio input, MIDI, or both.
        bool anyArmedAudio = false, anyArmedMidi = false;
        for (const auto track : model.tracks())
            if (ProjectModel::getTrackArmed (track))
            {
                if (track[ids::kind].toString() == "audio") anyArmedAudio = true;
                if (track[ids::kind].toString() == "midi")  anyArmedMidi  = true;
            }

        if (! anyArmedAudio && ! anyArmedMidi)
        {
            statusLabel.setText (juce::String::fromUTF8 ("Arm a track first (R on a mixer strip) — then Rec."),
                                 dontSendNotification);
            return;
        }

        if (anyArmedAudio)
        {
            auto* device = deviceManager.getCurrentAudioDevice();
            const auto activeInputs = activeInputChannels();
            bool needsHardwareInput = false;
            for (const auto track : model.tracks())
                needsHardwareInput = needsHardwareInput
                    || (track[ids::kind].toString() == "audio"
                        && ProjectModel::getTrackArmed (track)
                        && ProjectModel::getTrackRecordSource (track).isEmpty());
            if (device == nullptr || (needsHardwareInput && activeInputs.empty()))
            {
                statusLabel.setText (device == nullptr
                                         ? "No active audio device. Choose one in Settings > Audio."
                                         : "No active audio input. Choose one in Settings > Audio.",
                                     dontSendNotification);
                return;
            }
            const double rate = device->getCurrentSampleRate();

            // Takes land in the project folder's Recordings/ (or ~/Music until
            // the project is saved — then the next save collects them in).
            auto folder = projectFile != File()
                              ? projectFile.getParentDirectory().getChildFile ("Recordings")
                              : File::getSpecialLocation (File::userMusicDirectory)
                                    .getChildFile ("Dish Soap Recordings");
            const auto stamp = Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S");
            audioTakeTargets.clear();
            int resampleCount = 0;

            auto abandonStartedTakes = [this]
            {
                for (auto& target : audioTakeTargets)
                {
                    const auto partial = target->recorder.finish();
                    if (partial.existsAsFile() && ! target->recorder.hasError())
                        partial.deleteFile();
                }
                audioTakeTargets.clear();
            };

            for (const auto track : model.tracks())
            {
                if (track[ids::kind].toString() != "audio"
                    || ! ProjectModel::getTrackArmed (track))
                    continue;

                int first = 0;
                int width = 2;
                int resampleSlot = -1;
                const auto internalSource = ProjectModel::getTrackRecordSource (track);
                if (internalSource.isNotEmpty())
                {
                    if (resampleCount >= PlaybackEngine::maxResampleTargets)
                    {
                        abandonStartedTakes();
                        statusLabel.setText (
                            "At most " + String (PlaybackEngine::maxResampleTargets)
                            + " bus/master resample tracks can record at once.",
                            dontSendNotification);
                        return;
                    }

                    if (internalSource != "master")
                    {
                        const auto source = model.getTrackById (internalSource);
                        const int sourceIndex = model.tracks().indexOf (source);
                        const auto kind = source[ids::kind].toString();
                        if (sourceIndex < 0 || (kind != "bus" && kind != "return"))
                        {
                            abandonStartedTakes();
                            statusLabel.setText (
                                track[ids::name].toString()
                                + " has a missing resample source. Choose another input.",
                                dontSendNotification);
                            return;
                        }
                    }
                    resampleSlot = resampleCount++;
                }
                else
                {
                    const int physical = ProjectModel::getTrackInputChannel (track);
                    first = compactInputChannel (physical);
                    width = ProjectModel::getTrackInputChannels (track);
                    if (first < 0)
                    {
                        abandonStartedTakes();
                        statusLabel.setText (
                            track[ids::name].toString() + " is routed to unavailable input "
                            + String (physical + 1) + ". Choose another input on its mixer strip.",
                            dontSendNotification);
                        return;
                    }
                    // One-channel interfaces resolve the default stereo route to
                    // mono. Explicit higher routes still fail above rather than
                    // silently recording a blank file.
                    if (width == 2 && compactInputChannel (physical + 1) != first + 1)
                    {
                        if (physical == 0 && ! track.hasProperty (ids::inputChannel)
                                          && ! track.hasProperty (ids::inputChannels))
                            width = 1;
                        else
                        {
                            abandonStartedTakes();
                            statusLabel.setText (
                                track[ids::name].toString() + " needs inputs "
                                + String (physical + 1) + "/" + String (physical + 2)
                                + ", but the pair is not active.", dontSendNotification);
                            return;
                        }
                    }
                }

                auto target = std::make_unique<ActiveAudioTake> (
                    track[ids::id].toString(), first, width, drainBuffer.getNumSamples(),
                    resampleSlot);
                target->resampleSourceId = internalSource;
                auto trackName = File::createLegalFileName (track[ids::name].toString()).trim();
                if (trackName.isEmpty()) trackName = "Track";
                const auto file = folder.getNonexistentChildFile (
                    "Take " + stamp + " - " + trackName, ".wav", false);

                if (! target->recorder.start (file, rate, width, settings.getRecordBitDepth()))
                {
                    abandonStartedTakes();
                    statusLabel.setText ("Couldn't create " + file.getFullPathName(),
                                         dontSendNotification);
                    return;
                }
                mediaHistory.protect (file); // live/failed takes have no Source yet
                audioTakeTargets.push_back (std::move (target));
            }
            // Publish the active source IDs and their current graph indices in
            // one immutable snapshot. Later track reorders rebuild the same
            // mapping; a deleted source maps to silence, never another track.
            rebuildEngineState();
        }

        if (anyArmedMidi)
        {
            // A completed take normally leaves this empty. Reset here too so
            // an interrupted/failed previous take cannot leak into the next.
            midiRecFifo.reset();
            midiTakeEvents.clear();
            midiRecordOverflowed.store (false, std::memory_order_relaxed);
            midiRecording.store (true, std::memory_order_release);
        }

        // Finish any queued stopped Step gesture before realtime recording
        // takes ownership of incoming MIDI. Its later note-off must not keep a
        // Step chord latched or cause the performance to be written twice.
        drainRetrospectiveEvents();
        editor.cancelStepRecordChord();

        // Count-in from a standing start: pre-roll N bars of clicks before capture.
        if (engine.getCountInBars() > 0 && ! engine.isPlaying()
            && ! settings.getMidiClockInputEnabled())
            engine.requestCountIn();
        const bool punchIn = engine.isPlaying();   // rolling already = a punch, not a start
        engine.startRecording();
        if (! engine.isPlaying())
        {
            if (settings.getMidiClockInputEnabled())
                statusLabel.setText (
                    "Record armed - waiting for the external MIDI transport.",
                    dontSendNotification);
            else
            {
                engine.play();
                publishMidiClockTransport();
                publishAbletonLinkTransport();
            }
        }

        if (punchIn)
        {
            const auto tempo = model.tempoMap();
            const auto bb = model.timeSignatureMap().toBarBeatAtQuarter (
                tempo.toQuarters (engine.getPlayheadSeconds()));
            statusLabel.setText ("Punched in at bar " + String (bb.bar)
                                 + " - Rec again to punch out.", dontSendNotification);
        }
    }

    void MainComponent::drainRecording()
    {
        // Audio: ring → WAV (or just empty the ring on a MIDI-only take so it
        // can't overflow).
        if (! audioTakeTargets.empty() || engine.isRecording())
        {
            while (true)
            {
                const int n = engine.popRecorded (drainBuffer);
                if (n <= 0)
                    break;
                for (auto& target : audioTakeTargets)
                    if (target->recorder.isActive() && target->resampleSlot < 0)
                    {
                        TakeRecorder::copyInputRoute (
                            drainBuffer, target->routedBuffer,
                            target->firstChannel, target->numChannels, n);
                        target->recorder.append (target->routedBuffer, n);
                    }
            }

            while (true)
            {
                const int n = engine.popResampled (resampleDrainBuffer);
                if (n <= 0)
                    break;
                for (auto& target : audioTakeTargets)
                    if (target->recorder.isActive() && target->resampleSlot >= 0)
                    {
                        TakeRecorder::copyInputRoute (
                            resampleDrainBuffer, target->routedBuffer,
                            target->resampleSlot * 2, 2, n);
                        target->recorder.append (target->routedBuffer, n);
                    }
            }
        }

        // MIDI: ring → take event list.
        const int midiReady = midiRecFifo.getNumReady();
        if (midiReady > 0)
        {
            int s1, n1, s2, n2;
            midiRecFifo.prepareToRead (midiReady, s1, n1, s2, n2);
            for (int i = 0; i < n1; ++i) midiTakeEvents.push_back (midiRecRing[(size_t) (s1 + i)]);
            for (int i = 0; i < n2; ++i) midiTakeEvents.push_back (midiRecRing[(size_t) (s2 + i)]);
            midiRecFifo.finishedRead (n1 + n2);
        }
    }

    void MainComponent::stopRecordingAndPlaceTake()
    {
        // Punching OUT leaves the transport rolling, so the next Rec press
        // punches back in. Stopping the transport is the Stop button's job.
        const bool punchOut = engine.isPlaying();
        const bool hadMidiRecording = midiRecording.exchange (false, std::memory_order_acq_rel);
        while (midiRecordWriters.load (std::memory_order_acquire) > 0)
            juce::Thread::yield();
        engine.stopRecording();
        drainRecording();                    // pull the tails out of the FIFOs
        const auto loopBoundaries = engine.getRecordLoopBoundaries();

        if (hadMidiRecording)
            placeMidiTake (loopBoundaries);

        struct FinishedTake
        {
            juce::String trackId;
            juce::File file;
            int resampleSlot;
            juce::int64 samplesWritten;
        };
        std::vector<FinishedTake> finishedTakes;
        StringArray failedRecordings;
        finishedTakes.reserve (audioTakeTargets.size());
        for (auto& target : audioTakeTargets)
        {
            const auto samplesWritten = target->recorder.getSamplesWritten();
            const auto file = target->recorder.finish();
            if (target->recorder.hasError() || ! file.existsAsFile())
                failedRecordings.add (file.getFullPathName());
            else
                finishedTakes.push_back (
                    { target->trackId, file, target->resampleSlot, samplesWritten });
        }
        audioTakeTargets.clear();

        // Record/IO latency compensation: audio that reached the file passed
        // through the input AND output buffers of the interface, so it arrived
        // round-trip-latency LATE relative to what was heard. Shift the clip
        // earlier by that amount and the take sits exactly in time.
        //
        // Priority: a loopback-MEASURED value for this device (Audio Settings ▸
        // Calibrate) beats the driver-reported one; the manual offset trims on
        // top of either.
        double latencySeconds = 0.0;
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            const double measuredMs = settings.getMeasuredLatencyMs (device->getName());
            if (measuredMs >= 0.0)
                latencySeconds = measuredMs / 1000.0;
            else
                latencySeconds = (device->getInputLatencyInSamples()
                                  + device->getOutputLatencyInSamples())
                                 / device->getCurrentSampleRate();
        }
        latencySeconds += settings.getRecordOffsetMs() / 1000.0;

        if (! finishedTakes.empty())
            model.undo.beginNewTransaction (finishedTakes.size() > 1
                                                ? "Record multiple takes" : "Record take");
        for (const auto& finished : finishedTakes)
        {
            auto track = model.getTrackById (finished.trackId);
            if (track.isValid() && track[ids::kind].toString() == "audio")
            {
                const double takeLatency = finished.resampleSlot >= 0
                    ? engine.getResampleLatencySamples (finished.resampleSlot)
                        / juce::jmax (1.0, engine.getSampleRate())
                    : latencySeconds;
                const double startSeconds = juce::jmax (0.0,
                    engine.getRecordStartSeconds() - takeLatency);
                const double takeLen = (double) finished.samplesWritten
                                     / juce::jmax (1.0, engine.getSampleRate());
                // Replace clears the punched span BEFORE the new clip lands, so
                // the take is the only thing there rather than the top layer of
                // a stack. Done per track, and only inside the recorded span -
                // a punch must not disturb anything either side of it.
                if (audioRecordMode == 2)
                    model.clearClipRange (track, startSeconds, startSeconds + takeLen);

                const bool stackLoopPasses = audioRecordMode == 0
                    && loopOnCache && loopEndCache > loopStartCache
                    && ! loopBoundaries.empty();
                if (stackLoopPasses)
                {
                    // Keep one uninterrupted WAV per armed track, then place
                    // each sample-accurate cycle as an offset clip over the
                    // loop region. Reusing one Source makes stacking cheap and
                    // lets the normal take-group machinery keep the last pass
                    // active while exposing earlier passes in take lanes.
                    const auto sourceId = model.addAudioSource (finished.file);
                    auto sample = loadSampleWithProgress (
                        sourceId, finished.file, "Finalizing recording");
                    if (sample == nullptr || sample->lengthSeconds <= 1.0e-4)
                    {
                        model.discardUnusedAudioSource (sourceId);
                        continue;
                    }

                    const auto passes = TakeRecorder::planLoopPasses (
                        finished.samplesWritten, loopBoundaries,
                        startSeconds, juce::jmax (0.0, loopStartCache - takeLatency));
                    int passNumber = 1;
                    for (const auto& pass : passes)
                    {
                        const double length = (double) pass.numSamples
                                            / juce::jmax (1.0, engine.getSampleRate());
                        if (length <= 1.0e-4)
                            continue;
                        auto clip = model.addClip (
                            track, sourceId, pass.timelineStartSeconds, length,
                            finished.file.getFileNameWithoutExtension()
                                + " - Pass " + String (passNumber++));
                        model.setClipOffsetSeconds (
                            clip, (double) pass.sourceOffsetSamples
                                      / juce::jmax (1.0, engine.getSampleRate()),
                            &model.undo);
                        if (! settings.getImportFollowsTempo())
                            model.setClipFollowTempo (clip, false);
                        model.recordTakeStash (track, clip);
                    }
                }
                else
                {
                    auto clip = addClipFromFile (finished.file, track, startSeconds);
                    // Take mode stashes whatever the take covers so it can be
                    // comped back; Layer leaves old clips playing alongside.
                    if (clip.isValid() && audioRecordMode == 0)
                        model.recordTakeStash (track, clip);
                }
            }
        }
        rebuildEngineState();

        const bool audioOverflowed = engine.hadRecordOverflow();
        const bool midiOverflowed = midiRecordOverflowed.exchange (false, std::memory_order_acq_rel);
        if (! failedRecordings.isEmpty())
        {
            statusLabel.setText (juce::String::fromUTF8 ("Recording write failed — partial files retained for recovery."),
                                 dontSendNotification);
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Recording could not be saved completely",
                "A disk write or recording-file finalization failed. The affected takes were not "
                "placed and did not replace existing clips. Any partial files have been kept at:\n\n"
                + failedRecordings.joinIntoString ("\n")
                + "\n\nCheck free space and disk permissions before recording again.");
        }
        else if (audioOverflowed || midiOverflowed)
            statusLabel.setText (midiOverflowed && ! audioOverflowed
                                     ? "Warning: MIDI input overflowed during recording (UI stall)."
                                     : audioOverflowed && ! midiOverflowed
                                         ? "Warning: audio input overflowed during recording (UI stall)."
                                         : "Warning: audio and MIDI input overflowed during recording (UI stall).",
                                 dontSendNotification);
        else if (punchOut)
            statusLabel.setText ("Punched out - still rolling. Rec to punch in again.",
                                 dontSendNotification);
    }

    void MainComponent::placeMidiTake (const std::vector<juce::int64>& loopBoundaries)
    {
        if (midiTakeEvents.empty())
            return;

        const double takeStart = engine.getRecordStartSeconds();
        const double takeEnd   = engine.getPlayheadSeconds();
        const auto songTempo = model.tempoMap();

        // 1) Pair note-ons with note-offs into a NEUTRAL take (take-relative
        //    times), so it can be written into a fresh Source or merged into an
        //    existing one without redoing the pairing.
        struct TakeNote { int note; double start, len; float vel; int chan; };
        struct TakePoint { juce::String paramRef; double time; float value; int chan; };
        struct PlacedTakeNote { TakeNote take; juce::ValueTree note; };
        std::vector<TakeNote>  takeNotes;
        std::vector<TakePoint> takePoints;

        // Build a take from one range of events. `segStart` anchors the
        // relative times; notes still held at `segEnd` are closed there.
        auto buildTake = [] (std::vector<MidiRecEvent>::const_iterator beginIt,
                             std::vector<MidiRecEvent>::const_iterator endIt,
                             double segStart, double segEnd,
                             std::vector<TakeNote>& outNotes,
                             std::vector<TakePoint>& outPoints,
                             const std::vector<midi_take::ActiveNote>& activeAtStart,
                             std::vector<midi_take::ActiveNote>* activeAtEnd) -> double
        {
            const auto take = midi_take::build (
                beginIt, endIt, segStart, segEnd, activeAtStart, activeAtEnd);
            outNotes.reserve (outNotes.size() + take.notes.size());
            for (const auto& note : take.notes)
                outNotes.push_back ({ note.note, note.start, note.length,
                                      note.velocity, note.channel });
            outPoints.reserve (outPoints.size() + take.points.size());
            for (const auto& point : take.points)
                outPoints.push_back ({ point.paramRef, point.time, point.value,
                                       point.channel });
            return take.contentEnd;
        };

        // MPE controllers become note-local dimensions on the held member
        // channel; ordinary controllers (and events outside any held note)
        // remain source lanes. `toSourceQ` composes the take's relative seconds
        // into whichever source domain is being written.
        auto placeTakePoint = [&] (juce::ValueTree src,
                                   const std::vector<PlacedTakeNote>& placed,
                                   const TakePoint& point, bool mpe,
                                   auto&& toSourceQ)
        {
            juce::String dimension;
            if      (point.paramRef == "pitchbend") dimension = "pitch";
            else if (point.paramRef == "chanpress") dimension = "pressure";
            else if (point.paramRef == "cc74")      dimension = "timbre";

            if (mpe && dimension.isNotEmpty())
            {
                const PlacedTakeNote* owner = nullptr;
                for (const auto& candidate : placed)
                    if (candidate.take.chan == point.chan
                        && point.time >= candidate.take.start - 1.0e-6
                        && point.time <= candidate.take.start + candidate.take.len + 1.0e-6
                        && (owner == nullptr || candidate.take.start > owner->take.start))
                        owner = &candidate;
                if (owner != nullptr)
                {
                    model.addNoteExpressionPoint (
                        owner->note, dimension,
                        juce::jmax (0.0, toSourceQ (point.time)
                                            - toSourceQ (owner->take.start)),
                        point.value);
                    return;
                }
            }

            model.addControllerPointBeats (
                model.getOrCreateControllerLane (
                    src, ProjectModel::controllerParamRef (point.paramRef, point.chan)),
                juce::jmax (0.0, toSourceQ (point.time)), point.value);
        };

        // Loop-record: the playhead WRAPS at the loop end, so a timestamp going
        // backwards marks a new pass. Every mode needs the pass windows to map
        // wrapped events correctly. New Take stores separate takes; Overdub and
        // Replace merge their passes onto one loop-relative Source below.
        const auto recordPasses = midi_take::passes (
            midiTakeEvents, takeStart, takeEnd,
            loopOnCache, loopStartCache, loopEndCache, loopBoundaries);

        model.undo.beginNewTransaction ("Record MIDI take");

        if (midiRecordMode == 0 && recordPasses.size() > 1)
        {
            // One Source + clip per pass; recordTakeStash after each placement
            // demotes the previous pass into the take lane, so the LAST pass
            // ends up active - the same flow as repeated audio takes.
            std::vector<midi_take::ActiveNote> carriedNotes;
            for (size_t p = 0; p < recordPasses.size(); ++p)
            {
                const auto& pass = recordPasses[p];
                const auto segBegin = midiTakeEvents.begin() + (long) pass.begin;
                const auto segEnd   = midiTakeEvents.begin() + (long) pass.end;
                const double segStartT = pass.timelineStart;
                const double segEndT   = pass.timelineEnd;

                std::vector<TakeNote>  passNotes;
                std::vector<TakePoint> passPoints;
                std::vector<midi_take::ActiveNote> nextCarriedNotes;
                const double passEnd = buildTake (segBegin, segEnd, segStartT, segEndT,
                                                  passNotes, passPoints, carriedNotes,
                                                  &nextCarriedNotes);
                carriedNotes = std::move (nextCarriedNotes);
                if (passNotes.empty() && passPoints.empty())
                    continue;

                const auto passToQ = [&] (double relative)
                {
                    return songTempo.toQuarters (segStartT + relative)
                         - songTempo.toQuarters (segStartT);
                };
                for (auto track : model.tracks())
                    if (track[ids::kind].toString() == "midi"
                        && ProjectModel::getTrackArmed (track))
                    {
                        const auto srcId = model.addMidiSource();
                        auto src = model.getSourceById (srcId);
                        std::vector<PlacedTakeNote> placed;
                        for (const auto& tn : passNotes)
                        {
                            const double onQ = passToQ (tn.start);
                            const double offQ = passToQ (tn.start + tn.len);
                            auto added = model.addNoteBeats (
                                src, tn.note, onQ, offQ - onQ, tn.vel);
                            model.setNoteChannel (added, tn.chan);
                            placed.push_back ({ tn, added });
                        }
                        for (const auto& tp : passPoints)
                            placeTakePoint (src, placed, tp,
                                ProjectModel::getTrackMpeZone (track).enabled, passToQ);
                        auto clip = model.addClip (track, srcId, segStartT,
                                                   juce::jmax (passEnd, 0.5),
                                                   "Take " + juce::String ((int) p + 1));
                        model.recordTakeStash (track, clip);
                    }
            }
            return;
        }

        const bool wrapped = recordPasses.size() > 1;
        const double placementStart = wrapped ? loopStartCache : takeStart;
        const double placementEnd   = wrapped ? loopEndCache   : takeEnd;
        double lastEnd = 0.0;
        std::vector<midi_take::ActiveNote> carriedNotes;
        for (const auto& pass : recordPasses)
        {
            std::vector<TakeNote> passNotes;
            std::vector<TakePoint> passPoints;
            std::vector<midi_take::ActiveNote> nextCarriedNotes;
            const double passEnd = buildTake (
                midiTakeEvents.begin() + (long) pass.begin,
                midiTakeEvents.begin() + (long) pass.end,
                pass.timelineStart, pass.timelineEnd, passNotes, passPoints,
                carriedNotes, &nextCarriedNotes);
            carriedNotes = std::move (nextCarriedNotes);
            const double passOffset = pass.timelineStart - placementStart;
            for (auto& note : passNotes)
            {
                note.start += passOffset;
                takeNotes.push_back (note);
            }
            for (auto& point : passPoints)
            {
                point.time += passOffset;
                takePoints.push_back (point);
            }
            lastEnd = juce::jmax (lastEnd, passOffset + passEnd);
        }

        // 2) Per armed MIDI track: overdub merges into the clip the take landed
        //    on; otherwise (or with overdub off) a new Source + clip, shared
        //    per armed track. Separate Sources are intentional: an MPE track
        //    stores member-channel controllers on notes, while an ordinary
        //    track stores the same performance in global controller lanes.
        for (auto track : model.tracks())
        {
            if (track[ids::kind].toString() != "midi"
                || ! ProjectModel::getTrackArmed (track))
                continue;

            // The MIDI clip with the greatest overlap with the actual recorded
            // pass windows. This remains meaningful when the final playhead is
            // earlier than takeStart because the transport wrapped.
            juce::ValueTree target;
            double bestOverlap = 0.0;
            if (midiRecordMode != 0)
                for (const auto clip : track.getChildWithName (ids::Clips))
                {
                    auto src = model.getSourceById (clip[ids::contentRef]);
                    if (! src.isValid() || src[ids::type].toString() != "midi")
                        continue;
                    const double cs = model.clipStartSeconds (clip);
                    const double ce = cs + model.clipLengthSeconds (clip);
                    double ov = 0.0;
                    for (const auto& pass : recordPasses)
                        ov += juce::jmax (0.0,
                            juce::jmin (ce, pass.timelineEnd)
                                - juce::jmax (cs, pass.timelineStart));
                    if (ov > bestOverlap) { bestOverlap = ov; target = clip; }
                }

            if (target.isValid())
            {
                // Merge into the existing clip's Source, in ITS source time.
                // A note that began just before the clip clamps to the clip
                // start - slightly late beats losing the note entirely.
                auto src = model.getSourceById (target[ids::contentRef]);
                const double cs  = model.clipStartSeconds (target);
                const double clipStartQ = (double) target.getProperty (ids::start, 0.0);
                const double offQ = (double) target.getProperty (ids::contentOffset, 0.0);
                const music::TempoMap sourceScale (model.getBpm());
                std::vector<PlacedTakeNote> placed;

                // Replace: tape-style punch. Clear the take's span first -
                // notes always; controller points only on the lanes this take
                // actually writes, so a mod-wheel pass replaces mod-wheel
                // without touching pitch-bend you drew by hand.
                if (midiRecordMode == 2)
                {
                    std::set<juce::String> lanes;
                    for (const auto& tp : takePoints)
                        lanes.insert (ProjectModel::controllerParamRef (
                            tp.paramRef, tp.chan));
                    for (const auto& pass : recordPasses)
                    {
                        const double winStartQ = juce::jmax (
                            0.0, offQ + songTempo.toQuarters (pass.timelineStart)
                                - clipStartQ);
                        const double winEndQ = juce::jmax (
                            winStartQ, offQ + songTempo.toQuarters (pass.timelineEnd)
                                - clipStartQ);
                        const double winStart = sourceScale.toSeconds (winStartQ);
                        const double winEnd   = sourceScale.toSeconds (winEndQ);
                        model.clearNotesInRange (src, winStart, winEnd);
                        for (const auto& laneRef : lanes)
                            model.clearLanePointsInRange (
                                ProjectModel::getControllerLane (src, laneRef),
                                winStart, winEnd);
                    }
                }

                for (const auto& tn : takeNotes)
                {
                    const double absStart = placementStart + tn.start;
                    const double absEnd   = absStart + tn.len;
                    const double sourceStartQ = juce::jmax (
                        0.0, offQ + songTempo.toQuarters (absStart) - clipStartQ);
                    const double sourceEndQ = juce::jmax (
                        sourceStartQ, offQ + songTempo.toQuarters (absEnd) - clipStartQ);
                    auto added = model.addNoteBeats (src, tn.note, sourceStartQ,
                                                     sourceEndQ - sourceStartQ, tn.vel);
                    model.setNoteChannel (added, tn.chan);
                    placed.push_back ({ tn, added });
                }
                const auto targetToQ = [&] (double relative)
                {
                    return juce::jmax (0.0, offQ + songTempo.toQuarters (
                                                    placementStart + relative)
                                                    - clipStartQ);
                };
                for (const auto& tp : takePoints)
                    placeTakePoint (src, placed, tp,
                                    ProjectModel::getTrackMpeZone (track).enabled,
                                    targetToQ);

                // The take ran past the clip's end: grow the clip to keep the
                // new notes audible rather than silently clipping them off.
                const double needLen = (wrapped ? placementEnd
                                                : placementStart + lastEnd) - cs;
                if (needLen > model.clipLengthSeconds (target))
                    model.setClipLengthSeconds (target, needLen, &model.undo);
                continue;
            }

            {
                const auto newSourceId = model.addMidiSource();
                auto source = model.getSourceById (newSourceId);
                std::vector<PlacedTakeNote> placed;
                for (const auto& tn : takeNotes)
                {
                    const double onQ = songTempo.toQuarters (placementStart + tn.start)
                                     - songTempo.toQuarters (placementStart);
                    const double offQ = songTempo.toQuarters (
                                            placementStart + tn.start + tn.len)
                                      - songTempo.toQuarters (placementStart);
                    auto added = model.addNoteBeats (source, tn.note, onQ, offQ - onQ, tn.vel);
                    model.setNoteChannel (added, tn.chan);
                    placed.push_back ({ tn, added });
                }
                const auto newToQ = [&] (double relative)
                {
                    return songTempo.toQuarters (placementStart + relative)
                         - songTempo.toQuarters (placementStart);
                };
                for (const auto& tp : takePoints)
                    placeTakePoint (source, placed, tp,
                                    ProjectModel::getTrackMpeZone (track).enabled,
                                    newToQ);
                model.addClip (track, newSourceId, placementStart,
                               wrapped ? placementEnd - placementStart
                                       : juce::jmax (lastEnd, 0.5),
                               "MIDI take");
            }
        }
    }

    bool MainComponent::keyPressed (const KeyPress& key)
    {
        if (key == KeyPress::escapeKey
            && midiLearnArmed.exchange (false, std::memory_order_acq_rel))
        {
            statusLabel.setText ("MIDI Learn cancelled.", juce::dontSendNotification);
            return true;
        }

        // '?' opens the keyboard-shortcut cheat-sheet (except while typing music).
        if (key.getTextCharacter() == '?' && ! qwertyMode)
        {
            openShortcuts();
            return true;
        }

        // Musical keys own both native letter cases before app shortcuts.
        // Also sample here when an editor forwards key presses but consumes
        // key-state notifications, so short taps need not wait for the timer.
        if (qwertyMode && isMusicalTypingKey (key))
        {
            pollQwertyKeys();
            return true;
        }

        // When the MIDI editor is open as the Edit view OR currently holds
        // keyboard focus (in the Arrange dock or a detached dock window),
        // note-edit keys target the piano roll instead of the timeline.
        const auto* focused = juce::Component::getCurrentlyFocusedComponent();
        const bool editorFocused = focused != nullptr
                                && (focused == &editor || editor.isParentOf (focused));
        const bool editing = editor.pianoVisible()
                          && (currentView == ShellView::edit || editorFocused);

        // Cmd+K: the command palette. Chosen over Cmd+P (print) and Cmd+Shift+P
        // (which collides with nothing here but is two modifiers for a thing
        // you reach for constantly).
        if (key == KeyPress ('k', ModifierKeys::commandModifier, 0))
        {
            openCommandPalette();
            return true;
        }

        // Cmd+Shift+D: distraction-free. Next to full screen conceptually, and
        // the two compose - chrome off, panels off.
        if (key == KeyPress ('d', ModifierKeys::commandModifier
                                      | ModifierKeys::shiftModifier, 0))
        {
            toggleDistractionFree();
            return true;
        }

       #if ! JUCE_MAC
        // Ctrl+Q quits (macOS gets Cmd+Q from its application menu).
        if (key == KeyPress ('q', ModifierKeys::commandModifier, 0))
        {
            if (auto* app = juce::JUCEApplicationBase::getInstance())
                app->systemRequestedQuit();
            return true;
        }
       #endif

        // Cmd+Ctrl+F: full screen, matching the macOS system shortcut so the
        // habit transfers rather than competing with it.
        if (key == KeyPress ('f', ModifierKeys::commandModifier | ModifierKeys::ctrlModifier, 0))
        {
            toggleFullScreen();
            return true;
        }

        // 1-5 pick the arrangement edit tool, the convention every DAW with a
        // tool palette uses. Not while typing music on the QWERTY keyboard, and
        // not with a modifier held (Cmd+1 etc. belong to the view switcher).
        if (! qwertyMode && ! key.getModifiers().isAnyModifierKeyDown())
        {
            const auto ch = key.getTextCharacter();
            if (ch >= '1' && ch <= '5')
            {
                const int toolIndex = (int) (ch - '1');
                timeline.setTool (static_cast<TimelineView::Tool> (toolIndex));
                return true;
            }
        }

        if (key == KeyPress::spaceKey)   // the universal DAW transport toggle
        {
            if (settings.getMidiClockInputEnabled())
            {
                statusLabel.setText (
                    engine.isPlaying()
                        ? "Transport is following the external MIDI Clock master."
                        : "Waiting for the external MIDI transport.",
                    dontSendNotification);
                return true;
            }
            if (engine.isPlaying())
            {
                if (transportBar.onStop) transportBar.onStop();
            }
            else if (transportBar.onPlay)
            {
                transportBar.onPlay();
            }
            return true;
        }

        // Shift+T is reachable with one hand, but is swallowed above while
        // QWERTY musical typing owns T as a black key.
        if (key == KeyPress ('T', ModifierKeys::shiftModifier, 0))
        {
            transportBar.tapTempo();
            return true;
        }

        if (key == KeyPress ('z', ModifierKeys::commandModifier, 0))
        {
            model.undo.undo();
            return true;
        }
        if (key == KeyPress ('z', ModifierKeys::commandModifier
                                      | ModifierKeys::shiftModifier, 0))
        {
            model.undo.redo();
            return true;
        }

        const auto deleteMods = key.getModifiers();
        const bool isDeleteKey =
            (key.getKeyCode() == KeyPress::deleteKey || key.getKeyCode() == KeyPress::backspaceKey)
            && ! deleteMods.isCommandDown() && ! deleteMods.isCtrlDown()
            && ! deleteMods.isAltDown();
        if (isDeleteKey)
        {
            if (editing)                        editor.deleteSelectedNotes();
            else if (deleteMods.isShiftDown())  timeline.rippleDeleteSelectedClip();
            else                                        timeline.deleteSelectedClip();
            return true;
        }

        // Step record owns the arrows while it is on: right = a rest, left =
        // step back. Nudge returns the moment the mode is off.
        if (editing && editor.stepRecordActive()
            && (key == KeyPress::leftKey || key == KeyPress::rightKey))
        {
            editor.stepCursorMove (key == KeyPress::rightKey ? +1 : -1);
            return true;
        }
        // Alt+arrows NAVIGATE (move the selection) where plain arrows NUDGE
        // (move the music). Without this the arrangement is mouse-only, which
        // is the accessibility barrier, not a convenience gap.
        if (key.getModifiers().isAltDown())
        {
            const int kc = key.getKeyCode();
            if (editing)
            {
                // In the MIDI editor the same idea walks notes instead of clips.
                if (kc == KeyPress::leftKey)  { editor.selectAdjacentNote (-1); return true; }
                if (kc == KeyPress::rightKey) { editor.selectAdjacentNote (+1); return true; }
            }
            else
            {
                if (kc == KeyPress::leftKey)  { timeline.selectAdjacentClip (-1);  return true; }
                if (kc == KeyPress::rightKey) { timeline.selectAdjacentClip (+1);  return true; }
                if (kc == KeyPress::upKey)    { timeline.selectAdjacentTrack (-1); return true; }
                if (kc == KeyPress::downKey)  { timeline.selectAdjacentTrack (+1); return true; }
            }
        }

        if (key == KeyPress::leftKey)  { editing ? editor.nudgeSelectedNotes (-1, 0) : timeline.nudgeSelectedClip (-1); return true; }
        if (key == KeyPress::rightKey) { editing ? editor.nudgeSelectedNotes (+1, 0) : timeline.nudgeSelectedClip (+1); return true; }
        if (editing && key == KeyPress::upKey)   { editor.nudgeSelectedNotes (0, +1); return true; }
        if (editing && key == KeyPress::downKey) { editor.nudgeSelectedNotes (0, -1); return true; }
        // Cmd+↑/↓ transposes the selection by a whole octave.
        if (editing && key == KeyPress (KeyPress::upKey,   ModifierKeys::commandModifier, 0)) { editor.transposeNotes (+12); return true; }
        if (editing && key == KeyPress (KeyPress::downKey, ModifierKeys::commandModifier, 0)) { editor.transposeNotes (-12); return true; }

        // Zoom: Cmd+= / Cmd+- (also the '+' key), Cmd+0 to fit the arrangement.
        if (key == KeyPress ('=', ModifierKeys::commandModifier, 0)
            || key == KeyPress ('+', ModifierKeys::commandModifier, 0))
        {
            timeline.zoomIn();
            return true;
        }
        if (key == KeyPress ('-', ModifierKeys::commandModifier, 0))
        {
            timeline.zoomOut();
            return true;
        }
        if (key == KeyPress ('0', ModifierKeys::commandModifier, 0))
        {
            timeline.zoomToFit();
            return true;
        }
        // Cmd+Shift+F: frame the selection. Cmd+0 stays "show me everything",
        // so the two zoom answers you actually want are one key apart.
        if (key == KeyPress ('f', ModifierKeys::commandModifier
                                      | ModifierKeys::shiftModifier, 0))
        {
            timeline.zoomToSelection();
            return true;
        }

        // Vertical zoom: the same keys plus Shift, so horizontal and vertical
        // zoom stay one idea rather than two unrelated shortcuts.
        if (key == KeyPress ('=', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)
            || key == KeyPress ('+', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            // Same keys, whichever surface is in front - taller tracks on the
            // timeline, taller pitch rows in the MIDI editor.
            if (editing) editor.zoomNotesIn();
            else         timeline.zoomVertIn();
            return true;
        }
        if (key == KeyPress ('-', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)
            || key == KeyPress ('_', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            if (editing) editor.zoomNotesOut();
            else         timeline.zoomVertOut();
            return true;
        }
        if (key == KeyPress ('0', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            if (editing) editor.zoomNotesReset();
            else         timeline.zoomVertReset();
            return true;
        }

        if (key == KeyPress ('e', ModifierKeys::commandModifier, 0))   // split at playhead
        {
            if (editing) editor.splitNotesAtPlayhead();
            else         timeline.splitClipAtPlayhead();
            return true;
        }

        if (key == KeyPress ('d', ModifierKeys::commandModifier, 0))   // duplicate
        {
            if (editing) editor.duplicateSelectedNotes();
            else         timeline.duplicateSelectedClip();
            return true;
        }

        if (editing && key == KeyPress ('a', ModifierKeys::commandModifier, 0))   // select all notes
        {
            editor.selectAllNotes();
            return true;
        }

        // Cmd+C/X/V: notes in the MIDI editor, clips on the timeline. Same keys,
        // whichever surface you are looking at.
        if (key == KeyPress ('c', ModifierKeys::commandModifier, 0))
        {
            if (editing) editor.copyNotes();
            else if (timeline.copySelectedClips())
                statusLabel.setText (String (model.clipboardNumClips()) + " clip(s) copied",
                                     dontSendNotification);
            return true;
        }
        if (key == KeyPress ('x', ModifierKeys::commandModifier, 0))
        {
            if (editing) editor.cutNotes();
            else if (timeline.cutSelectedClips())
                statusLabel.setText (String (model.clipboardNumClips()) + " clip(s) cut",
                                     dontSendNotification);
            return true;
        }
        // Cmd+Shift+V: paste notes back where they were copied from.
        if (key == KeyPress ('v', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
        {
            if (editing) editor.pasteNotesInPlace();
            return true;
        }

        if (key == KeyPress ('v', ModifierKeys::commandModifier, 0))
        {
            if (editing) editor.pasteNotes();
            else if (! timeline.pasteClipsAtPlayhead() && model.clipboardHasClips())
                statusLabel.setText ("Nothing pasted - the clipboard does not match this track",
                                     dontSendNotification);
            return true;
        }

        if (key == KeyPress (',', ModifierKeys::commandModifier, 0))   // settings
        {
            openSettings();
            return true;
        }

        if (key == KeyPress ('s', ModifierKeys::commandModifier, 0))   // save
        {
            saveProject();
            return true;
        }

        if (key == KeyPress ('s', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)
            || key == KeyPress ('S', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))   // save as
        {
            saveProjectInteractive();
            return true;
        }

        if (key == KeyPress::homeKey)   // return the playhead to the start
        {
            engine.seekSeconds (0.0);
            return true;
        }

        if (key == KeyPress ('m', ModifierKeys::noModifiers, 0))   // drop a marker
        {
            timeline.addMarkerAtPlayhead();
            return true;
        }

        // Everyday transport/track shortcuts (skipped in QWERTY-play mode, where
        // letters are piano keys — R isn't a piano key but L/S are, see the
        // swallow list at the top).
        if (key == KeyPress ('R', ModifierKeys::shiftModifier, 0))   // capture what was just played
        {
            captureRetrospective();
            return true;
        }
        if (key == KeyPress ('r', ModifierKeys::noModifiers, 0))   // record toggle
        {
            toggleRecord();
            return true;
        }
        if (key == KeyPress ('l', ModifierKeys::noModifiers, 0))   // loop toggle
        {
            timeline.setLoopEnabled (! timeline.isLooping());
            return true;
        }
        if (key == KeyPress ('s', ModifierKeys::noModifiers, 0))   // solo selected track
        {
            if (auto tr = model.tracks().getChild (timeline.getSelectedTrackIndex()); tr.isValid())
            {
                model.undo.beginNewTransaction ("Solo");
                model.setTrackSolo (tr, ! ProjectModel::getTrackSolo (tr));
            }
            return true;
        }
        if (key == KeyPress ('m', ModifierKeys::shiftModifier, 0))   // mute selected track
        {
            if (auto tr = model.tracks().getChild (timeline.getSelectedTrackIndex()); tr.isValid())
            {
                model.undo.beginNewTransaction ("Mute");
                model.setTrackMute (tr, ! ProjectModel::getTrackMute (tr));
            }
            return true;
        }

        return false;
    }

    void MainComponent::setQwertyMode (bool on)
    {
        qwertyMode = on;
        rail.setKeysOn (on);

        qwertyPlayer.setEnabled (on);   // off releases anything still held
        if (on)
            grabKeyboardFocus();   // route key events here
    }

    // MIDI panic: silence everything — the engine kills synth voices + all-sound-
    // off to instruments; here we also drop the audition voice and release any
    // held computer-keyboard / on-screen notes so nothing re-triggers.
    void MainComponent::panic()
    {
        engine.panic();
        engine.stopPreview();
        qwertyPlayer.releaseAll();
        keyboardState.allNotesOff (1);
    }

    // Computer keyboard → notes for the active MIDI track. keyStateChanged fires
    // on every key up/down; we poll each musical key and diff against what's
    // held, so press AND release are handled (no key-up event needed).
    bool MainComponent::keyStateChanged (bool)
    {
        if (! qwertyMode)
            return false;
        pollQwertyKeys();
        return true;
    }

    // The computer keyboard player reads the keys itself (from the X server
    // on Linux, so keys typed into a plug-in's editor count too) and keeps
    // its own timer; see ComputerKeyboardPlayer.h.
    void MainComponent::pollQwertyKeys()
    {
        if (qwertyMode)
            qwertyPlayer.poll();
    }

    // ── User actions ────────────────────────────────────────────────────────────
    void MainComponent::loadAudioFileInteractive()
    {
        chooser = std::make_unique<FileChooser> ("Add an audio file",
                                                 File::getSpecialLocation (File::userMusicDirectory),
                                                 samples.getWildcardPatterns());

        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (! file.existsAsFile())
                    return;

                // New clips land on the selected lane — if it can hold audio.
                auto track = model.tracks().getChild (timeline.getSelectedTrackIndex());
                if (! track.isValid() || track[ids::kind].toString() != "audio")
                {
                    for (auto t : model.tracks())
                        if (t[ids::kind].toString() == "audio") { track = t; break; }
                }
                if (! track.isValid())
                    return;   // no audio track to drop onto

                importAudioFiles ({ file.getFullPathName() },
                                  model.tracks().indexOf (track),
                                  engine.getPlayheadSeconds(), "Add audio clip");
            });
    }

    std::shared_ptr<const LoadedSample> MainComponent::loadSampleWithProgress (
        const juce::String& sourceId, const juce::File& file,
        const juce::String& title)
    {
        if (sourceId.isEmpty())
            return nullptr;
        if (auto cached = samples.getIfLoaded (sourceId))
            return cached;

        std::vector<audio_import::Request> requests;
        requests.push_back ({ file, sourceId });
        audio_import::Job job (std::move (requests), samples.getConfig(), title);
        const bool completed = job.runThread();
        auto items = job.takeItems();

        if (! completed || job.wasCancelled())
        {
            statusLabel.setText (title + " cancelled.", juce::dontSendNotification);
            return nullptr;
        }
        if (items.size() != 1 || ! items.front().ok())
        {
            statusLabel.setText (items.size() == 1 && items.front().error.isNotEmpty()
                                    ? items.front().error
                                    : "The audio file could not be loaded.",
                                 juce::dontSendNotification);
            return nullptr;
        }

        samples.adopt (sourceId, items.front().sample);
        return items.front().sample;
    }

    juce::ValueTree MainComponent::addClipFromFile (const juce::File& file, juce::ValueTree track,
                                                    double startSeconds,
                                                    std::shared_ptr<const LoadedSample> prepared)
    {
        const auto sourceId = model.addAudioSource (file);

        // The clip length has to match the audio, so the sample must be in hand
        // before the clip exists. An import has already decoded it on a worker
        // and hands it over here; recording finalization uses the same worker
        // bridge rather than ever decoding on the message thread.
        auto sample = prepared;
        if (sample != nullptr)
            samples.adopt (sourceId, sample);
        else
            sample = loadSampleWithProgress (sourceId, file, "Finalizing recording");

        if (sample == nullptr)
        {
            model.discardUnusedAudioSource (sourceId);
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Can't read file", file.getFileName() + " isn't a readable audio file.");
            return {};
        }

        if (sample->lengthSeconds <= 1.0e-4)
        {
            model.discardUnusedAudioSource (sourceId);
            return {};   // empty take (e.g. punch never entered the region) — nothing to place
        }

        auto clip = model.addClip (track, sourceId, startSeconds, sample->lengthSeconds,
                                   file.getFileNameWithoutExtension());
        // Honour the import default: pin the clip (no tempo stretch) unless the
        // user has opted to follow. Per-clip override lives in the clip editor.
        if (! settings.getImportFollowsTempo())
            model.setClipFollowTempo (clip, false);
        model.applyAutoCrossfades (track);
        return clip;
    }

    int MainComponent::importAudioFiles (const juce::StringArray& paths, int trackIndex,
                                          double startSeconds,
                                          const juce::String& transactionName)
    {
        const auto accepted = audio_file_drop::acceptedFiles (paths);
        if (accepted.isEmpty())
        {
            statusLabel.setText ("No readable audio files were dropped.",
                                 juce::dontSendNotification);
            return 0;
        }

        std::vector<audio_import::Request> requests;
        for (const auto& path : accepted)
            requests.push_back ({ juce::File (path), {} });

        // Decode everything first, off the message thread. Nothing touches the
        // project until this returns, so cancelling costs the user nothing.
        audio_import::Job job (std::move (requests), samples.getConfig());
        const bool completed = job.runThread();
        auto items = job.takeItems();

        audio_import::Summary summary;
        summary.cancelled = ! completed || job.wasCancelled();
        summary.createdTracks = trackIndex < 0;

        if (summary.cancelled)
        {
            statusLabel.setText (audio_import::describeOutcome (summary),
                                 juce::dontSendNotification);
            return 0;
        }

        // The project may have been closed or swapped while the worker ran; a
        // track index captured before then no longer means anything.
        auto target = trackIndex >= 0 && trackIndex < model.tracks().getNumChildren()
            ? model.tracks().getChild (trackIndex) : juce::ValueTree();
        if (trackIndex >= 0 && ! target.isValid())
        {
            summary.cancelled = true;
            statusLabel.setText ("The target track went away while the audio was loading;"
                                 " nothing was imported.", juce::dontSendNotification);
            return 0;
        }

        model.undo.beginNewTransaction (transactionName);
        double cursor = startSeconds;
        for (auto& item : items)
        {
            if (! item.ok())
            {
                ++summary.failed;
                continue;
            }
            auto track = target;
            if (! track.isValid())
                track = model.addAudioTrack (item.file.getFileNameWithoutExtension());

            auto clip = addClipFromFile (item.file, track, cursor, item.sample);
            if (! clip.isValid())
            {
                ++summary.failed;
                continue;
            }
            ++summary.imported;
            // A lane drop lays multiple files end-to-end in OS order. An
            // empty-space drop creates parallel tracks aligned at one time.
            if (target.isValid())
                cursor += model.clipLengthSeconds (clip);
        }

        if (summary.imported > 0 && projectFile != juce::File())
            model.collectMediaInto (projectFile.getParentDirectory());

        statusLabel.setText (audio_import::describeOutcome (summary),
                             juce::dontSendNotification);
        return summary.imported;
    }

    // ── Autosave + crash recovery ────────────────────────────────────────────
    bool MainComponent::preloadProjectAudio (const juce::String& title)
    {
        // Only what this project actually references, and only what is not
        // already decoded - reopening the same project should be instant.
        std::vector<audio_import::Request> requests;
        for (const auto source : model.sources())
        {
            if (source[ids::type].toString() != "audio")
                continue;
            const auto sourceId = source[ids::id].toString();
            const auto path = source[ids::file].toString();
            if (sourceId.isEmpty() || path.isEmpty() || samples.isLoaded (sourceId))
                continue;
            const juce::File file (path);
            // Missing media is reported separately by warnAboutMissingAudio;
            // there is nothing to decode and no point stalling on it here.
            if (file.existsAsFile())
                requests.push_back ({ file, sourceId });
        }

        if (requests.empty())
            return false;

        audio_import::Job job (std::move (requests), samples.getConfig(), title);
        const bool completed = job.runThread();

        bool adopted = false;
        for (auto& item : job.takeItems())
            if (item.ok() && item.sourceId.isNotEmpty())
            {
                samples.adopt (item.sourceId, item.sample);
                adopted = true;
            }

        // Cancelling is not a failure: the project still opens. Snapshot builds
        // never decode inline, so uncached clips remain silent until Play or an
        // explicit clip action retries through this worker.
        if (! completed || job.wasCancelled())
            statusLabel.setText (
                "Stopped loading audio early - press Play or open a clip to retry.",
                juce::dontSendNotification);
        return adopted;
    }

    juce::File MainComponent::autosaveFile()
    {
        if (projectFile != File())
            return projectFile.getSiblingFile (
                projectFile.getFileNameWithoutExtension() + ".autosave");
        return settings.dataFolder().getChildFile ("Untitled.autosave");
    }

    void MainComponent::doAutosave()
    {
        lastAutosaveMs = juce::Time::getMillisecondCounter();
        capturePluginStates();   // so a recovered project restores plugin sound
        auto f = autosaveFile();
        f.getParentDirectory().createDirectory();
        storeSessionStateInModel (projectFile);
        if (model.saveSnapshotTo (f))
            autosaveWritten = f;
    }

    void MainComponent::offerStartupRecovery()
    {
        const auto sidecar = settings.dataFolder().getChildFile ("Untitled.autosave");
        if (! sidecar.existsAsFile())
            return;

        auto* w = new AlertWindow ("Recover unsaved work?",
                                   "An autosave from a previous session was found "
                                   "(it wasn't saved before the app closed).",
                                   MessageBoxIconType::QuestionIcon);
        w->addButton ("Recover", 1);
        w->addButton ("Discard", 0);
        applyAlertActionRole (*w, "Recover", ActionRole::primary);
        applyAlertActionRole (*w, "Discard", ActionRole::quietDanger);
        w->enterModalState (true,
            ModalCallbackFunction::create (
                [safe = Component::SafePointer<MainComponent> (this), sidecar] (int r)
                {
                    if (safe == nullptr) return;
                    if (r == 1 && safe->model.loadFrom (sidecar))
                    {
                        safe->resetUiAfterDocumentReplacement();
                        // This recovered sidecar now belongs to the active
                        // document. A later Save/Discard must retire it rather
                        // than offering the same recovery again next launch.
                        safe->autosaveWritten = sidecar;
                        safe->vocalRenderCache.clear();
                        safe->engine.stop();
                        safe->engine.seekSeconds (0.0);
                        safe->setDirty (true);   // recovered work is UNSAVED
                        safe->refreshAbletonLink();
                        safe->syncInspectorToSelection (true);
                        safe->preloadProjectAudio();
                        safe->rebuildEngineState();
                        safe->warnAboutMissingAudio();
                        safe->scheduleMissingPluginCheck();
                    }
                    else if (r == 1)
                    {
                        AlertWindow::showMessageBoxAsync (
                            MessageBoxIconType::WarningIcon, "Recovery failed",
                            sidecar.getFileName() + " isn't a readable Dish Soap autosave. "
                                "It has been left in place.");
                    }
                    else
                        sidecar.deleteFile();    // explicitly declined: forget it
                }),
            true);
    }

    // Kept with the project but not undo steps: the loop region, which the
    // timeline and engine own while working, and the project's name, which
    // follows the file it is saved as (it said "Untitled" after Save As).
    void MainComponent::storeSessionStateInModel (const File& file)
    {
        model.state.setProperty (ids::loopRegionOn, loopOnCache, nullptr);
        model.state.setProperty (ids::loopRegionStart, loopStartCache, nullptr);
        model.state.setProperty (ids::loopRegionEnd, loopEndCache, nullptr);
        if (file != File())
            model.state.setProperty (ids::name, file.getFileNameWithoutExtension(), nullptr);
    }

    void MainComponent::resetUiAfterDocumentReplacement()
    {
        mediaHistory.reset();
        resetCaptureStateForDocumentReplacement();

        // A successful document replacement is the point at which Save or
        // Don't Save has actually taken effect. Retire this session's sidecar
        // before a later project autosave changes `autosaveWritten` and strands
        // the old recovery file on disk.
        if (autosaveWritten != File())
        {
            autosaveWritten.deleteFile();
            autosaveWritten = File();
        }

        // ValueTree nodes stay valid after they are detached. Clear every UI
        // handle that belonged to the previous document before accepting more
        // keyboard or pointer edits, otherwise those edits can never be saved.
        timeline.resetDocumentState();
        // The new document's loop region, or none: the previous project's
        // region must not carry over.
        timeline.setLoopRegion ((bool) model.state.getProperty (ids::loopRegionOn, false),
                                (double) model.state.getProperty (ids::loopRegionStart, 0.0),
                                (double) model.state.getProperty (ids::loopRegionEnd, 0.0));
        editor.setClips ({}, {});
        externalEdits.clear();
        inspectingMaster = false;
        masterAnchorTrackId.clear();
        lastInspectId.clear();
    }

    void MainComponent::resetCaptureStateForDocumentReplacement()
    {
        // A successful load/new replaces every track and Source. No realtime
        // producer or deferred event from the previous document may survive it:
        // otherwise a later take (or Step/Capture MIDI) can write old notes into
        // the new project. Normal UI paths finalize recording at the discard
        // gate; this is the last-resort cleanup for recovery/programmatic paths.
        midiRecording.store (false, std::memory_order_release);
        while (midiRecordWriters.load (std::memory_order_acquire) > 0)
            juce::Thread::yield();
        engine.stopRecording();
        engine.stop();
        drainRecording();

        for (auto& target : audioTakeTargets)
        {
            const auto partial = target->recorder.finish();
            if (partial.existsAsFile() && ! target->recorder.hasError())
                partial.deleteFile();
        }
        audioTakeTargets.clear();
        midiRecFifo.reset();
        midiTakeEvents.clear();
        midiRecordOverflowed.store (false, std::memory_order_relaxed);

        // Releasing computer/on-screen notes can enqueue retrospective note-offs.
        // Do that first, then clear both sides of the retrospective handoff while
        // excluding its MIDI/message-thread producers.
        panic();
        {
            const juce::SpinLock::ScopedLockType writerLock (retroWriterLock);
            retroFifo.reset();
        }
        retroBuffer.clear();
        retroOverflowed.store (false, std::memory_order_relaxed);

        // These queues contain actions, not durable project data. A controller
        // move, transport locate, or surface command received for the old
        // document must not execute against the first matching track/plugin in
        // the replacement document on the next timer tick.
        const auto discardQueued = [] (juce::AbstractFifo& fifo)
        {
            int s1, n1, s2, n2;
            fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
            fifo.finishedRead (n1 + n2);
        };
        discardQueued (midiSyncFifo);
        discardQueued (midiControlFifo);
        discardQueued (controlSurfaceFifo);
        midiSyncOverflowed.store (false, std::memory_order_relaxed);
        midiControlOverflowed.store (false, std::memory_order_relaxed);
        controlSurfaceOverflowed.store (false, std::memory_order_relaxed);
        midiLearnArmed.store (false, std::memory_order_release);
        midiLearnTargetType.clear();
        midiLearnTargetId.clear();
        midiLearnTargetParam = -1;
        midiCommandPressed.clear();

        midiClockFollower.reset();
        mtcDecoder.reset();
        pendingMidiSongPosition = -1;
        externalClockTransportRunning = false;
        externalMtcRunning = false;
        externalMachineTransportRunning = false;
        externalClockPulses = 0;
        mmcShuttleDirection = 0;
        controlSurfaceShuttleDirection = 0;
        controlSurfaceBank = 0;

        launcherCaptureArmed = false;
        launcher.setCaptureArmed (false);
        capPrev.fill (-1);
        capStart.fill (0.0);
        capEvents.clear();
        capShownCount = -1;
        engine.stopAllLauncher();
    }

    void MainComponent::openProjectFile (const File& file)
    {
        engine.stop();
        publishAbletonLinkTransport();
        const bool restoringVersion = project_versions::isVersion (file);
        const auto versionName = restoringVersion ? project_versions::nameFor (file) : String();
        const auto restoredProject = project_backups::originalProjectFor (file);
        const bool restoringArchive = restoredProject != File();
        if (model.loadFrom (file))
        {
            resetUiAfterDocumentReplacement();
            vocalRenderCache.clear();
            projectFile = restoringArchive
                ? (restoredProject.existsAsFile() ? restoredProject : File())
                : file;
            if (projectFile != File())
                settings.addRecentProject (projectFile);
            engine.seekSeconds (0.0);
            // A backup is old work being restored over the original, so it is
            // deliberately dirty. A normal project is fresh from disk/clean.
            // Finish runtime restoration before acknowledging this document.
            // Pending rebuild delivery no longer controls dirty state.
            refreshAbletonLink();
            syncInspectorToSelection (true);
            // Decode first, so rebuildEngineState() below only hits the cache
            // instead of decoding every clip inline with the window frozen.
            preloadProjectAudio();
            rebuildEngineState();
            setDirty (restoringArchive);
            if (restoringArchive)
                savePointState = {};   // restored work has never been saved
            else
                markSavePoint();
            if (restoringArchive)
                statusLabel.setText ("Restored "
                                         + (restoringVersion
                                                ? "version " + (versionName.isNotEmpty()
                                                                     ? versionName : file.getFileName())
                                                : file.getFileName())
                                         + (projectFile != File()
                                                ? juce::String::fromUTF8 (" — Save updates ") + restoredProject.getFileName()
                                                : juce::String::fromUTF8 (" — use Save to choose a new project file")),
                                     dontSendNotification);
            warnAboutMissingAudio();
            scheduleMissingPluginCheck();
        }
        else
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Open failed", file.getFileName() + " isn't a Dish Soap project.");
        }
    }

    void MainComponent::warnAboutMissingAudio()
    {
        const auto missing = model.missingAudioFiles();
        if (missing.isEmpty())
            return;

        // Cap the list so a badly-moved project doesn't produce a wall of text.
        juce::String msg ("Some audio files couldn't be found - their clips "
                          "will play as silence:\n\n");
        const int shown = juce::jmin (8, missing.size());
        for (int i = 0; i < shown; ++i)
            msg << missing[i] << "\n";
        if (missing.size() > shown)
            msg << "...and " << juce::String (missing.size() - shown) << " more.";
        msg << "\nLocate... searches a folder (and its subfolders) for files "
               "with unambiguous names. For duplicate names, use Relink one file to choose explicitly.";

        auto win = std::make_shared<juce::AlertWindow> ("Missing audio files", msg,
                                                        juce::MessageBoxIconType::WarningIcon);
        win->addButton ("Locate...", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Relink one file...", 2);
        win->addButton ("OK", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = Component::SafePointer<MainComponent> (this), win] (int r)
            {
                if (safe == nullptr) return;
                if (r == 1) safe->locateMissingAudio();
                if (r == 2) safe->locateMissingAudioFile();
            }), false);
    }

    void MainComponent::locateMissingAudioFile()
    {
        Array<ValueTree> missing;
        StringArray labels;
        for (const auto source : model.sources())
        {
            const auto path = source[ids::file].toString();
            if (source[ids::type].toString() == "audio" && path.isNotEmpty()
                && ! File (path).existsAsFile())
            {
                missing.add (source);
                labels.add (path);
            }
        }
        if (missing.isEmpty()) return;
        auto window = std::make_shared<AlertWindow> ("Relink one audio file",
            "Choose the missing source, then select the correct replacement file.", MessageBoxIconType::QuestionIcon);
        window->addComboBox ("source", labels, "Missing source");
        window->getComboBoxComponent ("source")->setSelectedItemIndex (0, dontSendNotification);
        window->addButton ("Choose file...", 1);
        window->addButton ("Cancel", 0);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<MainComponent> (this), window, missing] (int result)
            {
                if (safe == nullptr || result != 1) return;
                const int selected = window->getComboBoxComponent ("source")->getSelectedItemIndex();
                if (! isPositiveAndBelow (selected, missing.size())) return;
                const auto source = missing[selected];
                if (! source.isAChildOf (safe->model.state)) return;
                safe->chooser = std::make_unique<FileChooser> ("Locate " + source[ids::file].toString(),
                    File::getSpecialLocation (File::userHomeDirectory), "*.wav;*.wave;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*.aac");
                safe->launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                    [safe, source] (const FileChooser& chooserResult)
                    {
                        if (safe == nullptr || ! source.isAChildOf (safe->model.state)) return;
                        const auto id = source[ids::id].toString();
                        if (! safe->model.relinkMissingAudioFile (id, chooserResult.getResult())) return;
                        safe->samples.invalidate (id);
                        safe->invalidateVocalRendersForSource (id);
                        safe->preloadProjectAudio ("Loading relinked audio");
                        if (safe == nullptr || ! source.isAChildOf (safe->model.state)) return;
                        safe->rebuildEngineState();
                        safe->warnAboutMissingAudio();
                    });
            }), false);
    }

    // Relink flow: pick a folder, match the missing files by name, repoint the
    // Sources, drop their stale cache entries so the next snapshot re-reads
    // from the new paths, then report - and re-offer the dialog if some files
    // are still missing, so a search across two folders is two passes, not a
    // dead end.
    void MainComponent::locateMissingAudio()
    {
        chooser = std::make_unique<FileChooser> ("Search this folder for the missing audio",
                                                 File::getSpecialLocation (File::userHomeDirectory));
        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
            [this, safe = Component::SafePointer<MainComponent> (this), documentSources = model.sources()] (const FileChooser& fc)
            {
                if (safe == nullptr || model.sources() != documentSources) return;
                const auto folder = fc.getResult();
                if (! folder.isDirectory())
                    return;

                const auto relinked = model.relinkMissingAudio (folder);
                for (const auto& id : relinked)
                {
                    samples.invalidate (id);   // stale decode: cached under the OLD path
                    invalidateVocalRendersForSource (id);
                }
                if (! relinked.isEmpty())
                {
                    preloadProjectAudio ("Loading relinked audio");
                    if (safe == nullptr || model.sources() != documentSources) return;
                    rebuildEngineState();
                }

                const auto stillMissing = model.missingAudioFiles();
                statusLabel.setText ("Relinked " + juce::String (relinked.size())
                                         + (relinked.size() == 1 ? " file" : " files")
                                         + (stillMissing.isEmpty() ? "."
                                            : "; " + juce::String (stillMissing.size()) + " still missing."),
                                     juce::dontSendNotification);
                if (! stillMissing.isEmpty())
                    warnAboutMissingAudio();   // another pass for a second folder
            });
    }

    // ── Unsaved-changes safety ───────────────────────────────────────────────
    void MainComponent::archiveUnusedProjectMedia()
    {
        if (! projectFile.existsAsFile())
            return;
        if (engine.isRecording() || ! audioTakeTargets.empty() || exporting.load()
            || engine.isRealtimeBounceCapturing())
        {
            statusLabel.setText ("Stop recording or exporting before archiving media.", dontSendNotification);
            return;
        }

        auto referenced = mediaHistory.files();
        for (const auto& source : model.sources())
        {
            if (source[ids::type].toString() != "audio")
                continue;

            const File file (source[ids::file].toString());
            if (file != File())
                referenced.push_back (file);
        }

        StringArray unreadable;
        const auto unused = project_media::findUnused (projectFile, referenced, &unreadable);
        if (! unreadable.isEmpty())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Media cleanup paused", "These saved projects or restore points could not be read. "
                "No files were moved:\n\n" + unreadable.joinIntoString ("\n"));
            return;
        }
        if (unused.empty())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Project media", "No unused project-owned audio was found.");
            return;
        }

        juce::int64 totalBytes = 0;
        for (const auto& file : unused)
            totalBytes += file.getSize();

        String message;
        message << "Move " << String (unused.size())
                << (unused.size() == 1 ? " unused audio file (" : " unused audio files (")
                << File::descriptionOfSizeInBytes (totalBytes)
                << ") into the project's Unused Media folder?\n\n";

        const auto root = projectFile.getParentDirectory();
        const auto shown = juce::jmin (6, static_cast<int> (unused.size()));
        for (int i = 0; i < shown; ++i)
            message << unused[static_cast<size_t> (i)].getRelativePathFrom (root) << "\n";
        if (static_cast<int> (unused.size()) > shown)
            message << "...and " << String (static_cast<int> (unused.size()) - shown)
                    << " more.\n";
        message << "\nFiles needed by saved projects, recovery/history, or this session's Undo are protected. "
                   "Only unreferenced audio inside Audio, Recordings, and Bounces is included. "
                   "Nothing is deleted, and external library files are never moved.";

        auto window = std::make_shared<AlertWindow> (
            "Archive unused project media?", message, MessageBoxIconType::QuestionIcon);
        window->addButton ("Archive", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*window, "Archive", ActionRole::primary);
        applyAlertActionRole (*window, "Cancel", ActionRole::quiet);

        Component::SafePointer<MainComponent> safe (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window, unused, documentSources = model.sources(), savedProject = projectFile] (int result)
            {
                if (result != 1 || safe == nullptr)
                    return;
                if (safe->model.sources() != documentSources || safe->projectFile != savedProject
                    || safe->engine.isRecording() || ! safe->audioTakeTargets.empty()
                    || safe->exporting.load() || safe->engine.isRealtimeBounceCapturing())
                {
                    safe->statusLabel.setText ("Media cleanup cancelled: the document or recording state changed.",
                                               dontSendNotification);
                    return;
                }

                // Re-check the live model at confirmation time. A recording or
                // other background operation may have made a previewed file a
                // Source while the dialog was open; such a file must stay put.
                auto currentReferences = safe->mediaHistory.files();
                for (const auto& source : safe->model.sources())
                    if (source[ids::type].toString() == "audio")
                    {
                        const File file (source[ids::file].toString());
                        if (file != File())
                            currentReferences.push_back (file);
                    }
                StringArray unreadableAtConfirmation;
                const auto stillUnused = project_media::findUnused (
                    safe->projectFile, currentReferences, &unreadableAtConfirmation);
                if (! unreadableAtConfirmation.isEmpty())
                {
                    safe->statusLabel.setText ("Media cleanup cancelled: a saved restore point could not be read.",
                                               dontSendNotification);
                    return;
                }
                std::vector<File> approved;
                for (const auto& file : unused)
                    if (std::find (stillUnused.begin(), stillUnused.end(), file)
                        != stillUnused.end())
                        approved.push_back (file);

                const auto archived = project_media::archiveUnused (safe->projectFile, approved);
                String status = "Archived " + String (archived.moved)
                    + (archived.moved == 1 ? " unused media file" : " unused media files");
                if (! archived.failed.empty())
                    status << "; " << String (archived.failed.size()) << " could not be moved";
                status << ".";
                safe->statusLabel.setText (status, dontSendNotification);

                if (! archived.failed.empty())
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Project media", status
                            + " Files that could not be moved were left in place.");
            }), false);
    }

    void MainComponent::editProjectMetadata()
    {
        const auto metadata = model.getProjectMetadata();
        auto window = std::make_shared<AlertWindow> (
            "Project metadata",
            "Saved with this project and embedded in final mix exports. "
            "ISRC may be entered with or without separators.",
            MessageBoxIconType::NoIcon);
        window->addTextEditor ("title", metadata.title, "Title:");
        window->addTextEditor ("artist", metadata.artist, "Artist:");
        window->addTextEditor ("isrc", metadata.isrc, "ISRC:");
        window->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*window, "Save", ActionRole::primary);
        applyAlertActionRole (*window, "Cancel", ActionRole::quiet);

        Component::SafePointer<MainComponent> safe (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window] (int result)
            {
                if (result != 1 || safe == nullptr)
                    return;
                ProjectMetadata updated {
                    window->getTextEditorContents ("title"),
                    window->getTextEditorContents ("artist"),
                    ProjectModel::normalizeIsrc (window->getTextEditorContents ("isrc"))
                };
                if (! ProjectModel::isValidIsrc (updated.isrc))
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Invalid ISRC",
                        "An ISRC must contain exactly 12 letters and digits "
                        "(for example USABC2600001). No metadata was changed.");
                    return;
                }
                safe->model.setProjectMetadata (updated);
                safe->statusLabel.setText ("Project metadata updated.", dontSendNotification);
            }), false);
    }

    void MainComponent::saveVersionSnapshot()
    {
        if (! projectFile.existsAsFile())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Save a version", "Save the project first, then create named versions.");
            return;
        }

        auto window = std::make_shared<AlertWindow> (
            "Save version snapshot",
            "This captures the current project and plugin state without overwriting "
            "the project or marking unsaved work as saved.",
            MessageBoxIconType::NoIcon);
        const auto metadata = model.getProjectMetadata();
        window->addTextEditor ("name", metadata.title.isNotEmpty()
                                           ? metadata.title + " checkpoint" : "Checkpoint",
                               "Version name:");
        window->addButton ("Save version", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*window, "Save version", ActionRole::primary);
        applyAlertActionRole (*window, "Cancel", ActionRole::quiet);

        Component::SafePointer<MainComponent> safe (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window] (int result)
            {
                if (result != 1 || safe == nullptr)
                    return;
                const auto name = window->getTextEditorContents ("name").trim();
                if (name.isEmpty())
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Version needs a name", "Enter a short name that identifies this state.");
                    return;
                }

                safe->capturePluginStates();
                safe->model.collectMediaInto (safe->projectFile.getParentDirectory());
                const auto version = project_versions::create (
                    safe->projectFile, safe->model.state, name);
                if (version.existsAsFile())
                    safe->statusLabel.setText (
                        "Saved version " + name + juce::String::fromUTF8 (" → ") + version.getFileName(),
                        dontSendNotification);
                else
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Version failed", "Couldn't write a version snapshot for this project.");
            }), false);
    }

    void MainComponent::openVersionSnapshot()
    {
        if (! projectFile.existsAsFile())
            return;
        confirmDiscardChanges ([safe = Component::SafePointer<MainComponent> (this)]
                               {
                                   if (safe != nullptr)
                                       safe->chooseVersionSnapshot();
                               },
                               "Save your changes before restoring a version?");
    }

    void MainComponent::chooseVersionSnapshot()
    {
        chooser = std::make_unique<FileChooser> (
            "Open a saved project version", project_versions::folderFor (projectFile),
            "*.dishsoap");
        launchChooser (FileBrowserComponent::openMode
                                  | FileBrowserComponent::canSelectFiles,
            [this] (const FileChooser& fc)
            {
                const auto version = fc.getResult();
                if (version == File())
                    return;
                if (! project_versions::isVersion (version))
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Not a version snapshot",
                        version.getFileName() + " is not a named Dish Soap version.");
                    return;
                }
                openProjectFile (version);
            });
    }

    feedback::SystemInfo MainComponent::systemInfoForReports()
    {
        feedback::SystemInfo info;
        if (auto* app = juce::JUCEApplicationBase::getInstance())
            info.appVersion = app->getApplicationVersion();
        info.packageKind = feedback::packageKind (
            juce::File::getSpecialLocation (juce::File::currentExecutableFile));
        info.operatingSystem = feedback::operatingSystemName();
        info.cpuArchitecture = feedback::cpuArchitecture();
        // The backend and its settings only: device names can carry a
        // person's name ("Sam's AirPods").
        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            info.audioBackend = device->getTypeName();
            info.sampleRate = device->getCurrentSampleRate();
            info.bufferSize = device->getCurrentBufferSizeSamples();
        }
        return info;
    }

    void MainComponent::setDirty (bool d, bool fromModel)
    {
        projectDirty = d;
        if (d && ! fromModel)
            changedOutsideModelSinceSave = true;
        refreshWindowTitle();
    }

    void MainComponent::markSavePoint()
    {
        savePointState = model.state.createCopy();
        changedOutsideModelSinceSave = false;
        savePointCheckPending = false;
    }

    void MainComponent::settleSavePoint()
    {
        if (! std::exchange (savePointCheckPending, false))
            return;
        if (projectDirty && ! changedOutsideModelSinceSave && savePointState.isValid()
            && model.state.isEquivalentTo (savePointState))
            setDirty (false);
    }

    void MainComponent::refreshWindowTitle()
    {
        const auto name = projectFile != File()
            ? projectFile.getFileNameWithoutExtension() : juce::String ("Untitled");

        // The top bar names the project too: a tablet has no window title bar.
        transportBar.setProject (name, projectDirty, projectFile != File());

        if (auto* w = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()))
            w->setName (name + (projectDirty ? " *" : "") + " - Dish Soap");
    }

    void MainComponent::confirmQuit (std::function<void()> quitNow)
    {
        confirmDiscardChanges (quitNow, "Save your changes before quitting?");
    }

    // Save / Don't Save / Cancel in front of anything that would drop unsaved
    // work, then run `proceed`. Clean projects skip the prompt entirely, so
    // callers can use this unconditionally.
    void MainComponent::confirmDiscardChanges (std::function<void()> proceed,
                                               const juce::String& question)
    {
        // A live take is unsaved work even though it has not reached the model
        // (and therefore the dirty flag) yet. Finalize it into the CURRENT
        // project before deciding whether there is anything to save/discard.
        if (engine.isRecording())
        {
            stopRecordingAndPlaceTake();
            engine.stop();
            publishAbletonLinkTransport();
        }

        if (! projectDirty)
        {
            if (proceed) proceed();
            return;
        }

        // Themed 3-button prompt with EXPLICIT return codes (no reliance on
        // platform message-box index conventions). Deleted when dismissed.
        auto* w = new AlertWindow ("Unsaved changes", question,
                                   MessageBoxIconType::QuestionIcon);
        w->addButton ("Save", 1);
        w->addButton ("Don't Save", 2);
        w->addButton ("Cancel", 0);
        applyAlertActionRole (*w, "Save", ActionRole::primary);
        applyAlertActionRole (*w, "Don't Save", ActionRole::danger);
        applyAlertActionRole (*w, "Cancel", ActionRole::quiet);
        w->enterModalState (true,
            ModalCallbackFunction::create (
                [safe = Component::SafePointer<MainComponent> (this), proceed] (int r)
                {
                    if (safe == nullptr) return;
                    if (r == 1)      safe->saveProject (proceed);
                    else if (r == 2) proceed();
                    // 0 = cancel: keep working
                }),
            true);
    }

    bool MainComponent::refuseRenderWhileRecording()
    {
        // An offline render stops and rewinds the transport and pauses input
        // capture, but recording would carry on afterwards with the transport
        // stopped: a hole in the take, then audio placed at the wrong time.
        if (! engine.isRecording())
            return false;
        statusLabel.setText ("Stop recording before exporting, freezing or bouncing.",
                             dontSendNotification);
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, "Recording in progress",
            "Stop recording before exporting, freezing, consolidating or bouncing. "
            "Rendering now would interrupt the take.");
        return true;
    }

    void MainComponent::saveProject (std::function<void()> onSaved, std::function<void()> onCancelled)
    {
        // Already saved: write in place. This is the save people press out of
        // habit; a chooser plus a "replace?" prompt every time trained them to
        // click through both, which is how projects get saved to the wrong place.
        if (projectFile.existsAsFile())
        {
            saveProjectTo (projectFile, std::move (onSaved));
            return;
        }
        saveProjectInteractive (std::move (onSaved), std::move (onCancelled));
    }

    void MainComponent::saveProjectInteractive (std::function<void()> onSaved,
                                                std::function<void()> onCancelled)
    {
        chooser = std::make_unique<FileChooser> ("Save project",
            projectFile.existsAsFile() ? projectFile
                : File::getSpecialLocation (File::userDocumentsDirectory)
                      .getChildFile ("Untitled.dishsoap"), "*.dishsoap");
        launchChooser (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [safe = Component::SafePointer<MainComponent> (this), onSaved, onCancelled] (const FileChooser& fc)
            {
                if (safe == nullptr) return;
                if (fc.getResult() == File())
                {
                    if (onCancelled) onCancelled();
                    return;
                }
                const auto file = save_target::project (fc.getResult());
                confirmFileOverwrite (file, [safe, file, onSaved]
                {
                    if (safe != nullptr) safe->saveProjectTo (file, onSaved);
                });
            });
    }

    void MainComponent::saveProjectTo (const File& file, std::function<void()> onSaved)
    {
        if (! file.getParentDirectory().createDirectory())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Save failed", "Couldn't create " + file.getParentDirectory().getFullPathName());
            return;
        }

        // The live take is not represented by the ValueTree until punch-out.
        // Finalize only after the destination/overwrite decision, so cancelling
        // Save does not interrupt recording and a successful Save always
        // contains everything the user had recorded up to that point.
        if (engine.isRecording())
        {
            stopRecordingAndPlaceTake();
            engine.stop();
            publishAbletonLinkTransport();
        }
        capturePluginStates();
        storeSessionStateInModel (file);
        const bool replacingExisting = file.existsAsFile();
        const auto backup = replacingExisting ? project_backups::create (file) : File();
        if (replacingExisting && ! backup.existsAsFile())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Backup failed", "The existing project was not replaced because its backup could not be created. "
                    "Choose a new save location or resolve the backup problem.");
            return;
        }
        StringArray uncollected;
        if (! model.saveTo (file, &uncollected))
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Save failed", "Couldn't write " + file.getFullPathName());
            updateStatusText();
            return;
        }
        projectFile = file;
        settings.addRecentProject (file);
        setDirty (false);
        markSavePoint();
        if (autosaveWritten != File())
        {
            autosaveWritten.deleteFile();
            autosaveWritten = File();
        }
        lastAutosaveMs = Time::getMillisecondCounter();
        statusLabel.setText ("Saved " + file.getFileName()
            + (uncollected.isEmpty() ? backup != File() ? " + backup" : ""
                                     : " - media collection incomplete"), dontSendNotification);
        Component::SafePointer<MainComponent> safe (this);
        if (! uncollected.isEmpty())
        {
            auto* alert = new AlertWindow ("Project saved; media collection incomplete",
                "The project was saved, but these missing or uncopied audio files are not safely collected. "
                "Keep their originals and resolve them before moving or sharing the project:\n\n"
                    + uncollected.joinIntoString ("\n"), MessageBoxIconType::WarningIcon);
            alert->addButton ("OK", 1);
            alert->enterModalState (true, ModalCallbackFunction::create (
                [safe, onSaved] (int) { if (safe != nullptr && onSaved) onSaved(); }), true);
        }
        else
        {
            Timer::callAfterDelay (2500, [safe] { if (safe != nullptr) safe->updateStatusText(); });
            if (onSaved) onSaved();
        }
    }

    void MainComponent::openProjectInteractive()
    {
        // Opening replaces the whole project, so it goes through the same
        // unsaved-changes gate as quitting. Recent-file clicks use it too -
        // there must be no path that drops work quietly.
        confirmDiscardChanges ([safe = Component::SafePointer<MainComponent> (this)]
                               {
                                   if (safe != nullptr) safe->chooseProjectFileInteractive();
                               },
                               "Save your changes before opening another project?");
    }

    void MainComponent::chooseProjectFileInteractive()
    {
        chooser = std::make_unique<FileChooser> ("Open project",
            File::getSpecialLocation (File::userDocumentsDirectory), "*.dishsoap");

        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (! file.existsAsFile())
                    return;

                // If a NEWER autosave sits beside the project, the last session
                // with it crashed — offer the recovered version first.
                const auto sidecar = file.getSiblingFile (
                    file.getFileNameWithoutExtension() + ".autosave");
                if (sidecar.existsAsFile()
                    && sidecar.getLastModificationTime() > file.getLastModificationTime())
                {
                    auto* w = new AlertWindow ("Recover autosaved version?",
                        "This project has an autosave NEWER than its last save "
                        "(a previous session may have crashed).",
                        MessageBoxIconType::QuestionIcon);
                    w->addButton ("Recover autosave", 1);
                    w->addButton ("Open saved version", 2);
                    Component::SafePointer<MainComponent> safe (this);
                    w->enterModalState (true,
                        ModalCallbackFunction::create (
                            [safe, file, sidecar] (int r)
                            {
                                if (safe == nullptr) return;
                                if (r == 1 && safe->model.loadFrom (sidecar))
                                {
                                    safe->resetUiAfterDocumentReplacement();
                                    safe->autosaveWritten = sidecar;
                                    safe->vocalRenderCache.clear();
                                    safe->engine.stop();
                                    safe->projectFile = file;      // saves go to the real project
                                    safe->engine.seekSeconds (0.0);
                                    safe->setDirty (true);         // recovered work is UNSAVED
                                    safe->refreshAbletonLink();
                                    safe->syncInspectorToSelection (true);
                                    safe->preloadProjectAudio();
                                    safe->rebuildEngineState();
                                    safe->warnAboutMissingAudio();
                                    safe->scheduleMissingPluginCheck();
                                }
                                else if (r == 1)
                                {
                                    AlertWindow::showMessageBoxAsync (
                                        MessageBoxIconType::WarningIcon, "Recovery failed",
                                        sidecar.getFileName() + " isn't a readable Dish Soap autosave. "
                                            "It has been left in place.");
                                }
                                else if (r == 2)
                                {
                                    sidecar.deleteFile();
                                    safe->openProjectFile (file);
                                }
                            }),
                        true);
                    return;
                }

                openProjectFile (file);
            });
    }

    double MainComponent::computeProjectLengthSeconds() const
    {
        double maxEnd = 0.0;
        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                maxEnd = juce::jmax (maxEnd,
                                     model.clipStartSeconds (clip) + model.clipLengthSeconds (clip));
        return maxEnd;
    }

    void MainComponent::exportMidiInteractive()
    {
        auto defaultFile = (projectFile != File()
                                ? projectFile.getParentDirectory().getChildFile (
                                      projectFile.getFileNameWithoutExtension())
                                : File::getSpecialLocation (File::userMusicDirectory)
                                      .getChildFile ("Dish Soap"))
                               .withFileExtension ("mid");

        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Export MIDI to…"), defaultFile, "*.mid");
        launchChooser (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
            [this] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File())
                    return;
                if (! file.hasFileExtension ("mid"))
                    file = file.withFileExtension ("mid");

                if (midiexport::writeProject (model, file))
                    statusLabel.setText ("Exported MIDI to " + file.getFileName(), dontSendNotification);
                else
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                        "Nothing to export",
                        "This project has no MIDI tracks. Add a MIDI track with some notes first.");
            });
    }

    void MainComponent::importDawProjectInteractive()
    {
        Component::SafePointer<MainComponent> safe (this);
        confirmDiscardChanges ([safe]
        {
            if (safe == nullptr) return;
            auto startDir = safe->projectFile != File()
                ? safe->projectFile.getParentDirectory()
                : File::getSpecialLocation (File::userMusicDirectory);
            safe->chooser = std::make_unique<FileChooser> (
                "Import DAWproject...", startDir, "*.dawproject");
            safe->launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                [safe] (const FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    const auto file = fc.getResult();
                    if (! file.existsAsFile())
                        return;

                    auto mediaDir = file.getParentDirectory().getChildFile (
                        file.getFileNameWithoutExtension() + "_DAWproject_Media");
                    if (! mediaDir.createDirectory().wasOk())
                        mediaDir = File::getSpecialLocation (File::userDocumentsDirectory)
                                       .getChildFile ("Dish Soap")
                                       .getChildFile ("Imported")
                                       .getChildFile (file.getFileNameWithoutExtension());

                    safe->engine.stop();
                    safe->publishAbletonLinkTransport();
                    const auto res = dawproject::importDawProject (safe->model, file, mediaDir);
                    if (! res.ok)
                    {
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "DAWproject import failed", res.error);
                        return;
                    }

                    safe->resetUiAfterDocumentReplacement();
                    safe->vocalRenderCache.clear();
                    safe->projectFile = File();
                    safe->engine.seekSeconds (0.0);
                    safe->refreshAbletonLink();
                    safe->syncInspectorToSelection (true);
                    safe->preloadProjectAudio();
                    safe->rebuildEngineState();
                    safe->setDirty (true);
                    safe->savePointState = {};
                    safe->statusLabel.setText (
                        "Imported " + file.getFileName() + ": "
                            + String (res.tracksImported) + " tracks, "
                            + String (res.audioClipsImported) + " audio clips, "
                            + String (res.midiClipsImported) + " MIDI clips",
                        dontSendNotification);
                    safe->warnAboutMissingAudio();
                });
        }, "Save your changes before importing a DAWproject?");
    }

    void MainComponent::exportDawProjectInteractive()
    {
        auto defaultFile = (projectFile != File()
                                ? projectFile.getParentDirectory().getChildFile (
                                      projectFile.getFileNameWithoutExtension())
                                : File::getSpecialLocation (File::userMusicDirectory)
                                      .getChildFile ("Dish Soap"))
                               .withFileExtension ("dawproject");

        chooser = std::make_unique<FileChooser> ("Export DAWproject...", defaultFile, "*.dawproject");
        launchChooser (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
            [this] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File())
                    return;
                if (! file.hasFileExtension ("dawproject"))
                    file = file.withFileExtension ("dawproject");

                const auto res = dawproject::exportDawProject (model, file);
                if (res.ok)
                    statusLabel.setText (
                        "Exported " + file.getFileName() + " ("
                            + String (res.tracksExported) + " tracks, "
                            + String (res.audioFilesEmbedded) + " audio files)",
                        dontSendNotification);
                else
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "DAWproject export failed", res.error);
            });
    }

    void MainComponent::showExportOptions (bool stems, const ExportParams* prefill,
                                           MixExportObserver observer, const juce::String& title)
    {
        const bool hasLoop = loopOnCache && loopEndCache > loopStartCache;
        double selFrom = 0.0, selTo = 0.0;
        const bool hasSelection = timeline.getSelectionSpan (selFrom, selTo);
        auto panel = std::make_unique<ExportOptionsPanel> (settings, hasLoop, stems, hasSelection);
        auto* p = panel.get();
        if (prefill != nullptr)
            p->prefill (*prefill);
        Component::SafePointer<FloatingWindow> win (
            showFloating (title.isNotEmpty() ? title : juce::String (stems ? "Export stems" : "Export mix"),
                          std::move (panel)));

        auto close = [win]() mutable
        {
            juce::MessageManager::callAsync ([win]() mutable
                { if (win != nullptr && win->onClose) win->onClose(); });
        };
        p->onCancel  = [close, observer]() mutable
        {
            close();
            if (observer) observer ({ "cancelled", "The user cancelled the Export window.", {}, {} });
        };
        p->onConfirm = [this, stems, close, observer] (const ExportParams& params) mutable
        {
            close();
            if (stems) exportStemsInteractive (params);
            else       exportMixInteractive (params, false, observer);
        };
        p->onQueue = [this, stems, close, observer] (const ExportParams& params) mutable
        {
            close();
            if (stems) exportStemsInteractive (params, true);
            else       exportMixInteractive (params, true, observer);
        };
    }

    void MainComponent::showExportQueue()
    {
        auto panel = std::make_unique<ExportQueuePanel> (exportQueue);
        auto* p = panel.get();
        Component::SafePointer<FloatingWindow> win (
            showFloating ("Export queue", std::move (panel)));
        auto close = [win]() mutable
        {
            juce::MessageManager::callAsync ([win]() mutable
                { if (win != nullptr && win->onClose) win->onClose(); });
        };
        p->onClose = close;
        p->onRun = [this, safe = Component::SafePointer<ExportQueuePanel> (p)]
        {
            if (safe != nullptr)
                safe->showRunning();
            const auto result = runExportQueue();
            if (safe != nullptr)
            {
                safe->refresh();
                safe->showRunResult (result);
            }
        };
    }

    ExportQueueRunSummary MainComponent::runExportQueue()
    {
        ExportQueueRunSummary summary;
        if (engine.isRecording() || engine.isRealtimeBounceCapturing())
        {
            summary.message = "Stop recording or realtime bounce before running the queue.";
            statusLabel.setText (summary.message, dontSendNotification);
            return summary;
        }

        std::vector<ExportQueueTask> pending;
        if (! prepareVocalRendersForExport())
        {
            summary.message = statusLabel.getText();
            return summary;
        }
        int preflightFailed = 0;
        for (auto& task : exportQueue)
            if (task.status == ExportQueueStatus::pending)
            {
                auto snapshot = task;
                bool missingTrack = false;
                for (auto& stem : snapshot.stems)
                    if (stem.trackId.isNotEmpty())
                    {
                        int currentIndex = -1;
                        int index = 0;
                        for (const auto track : model.tracks())
                        {
                            if (track[ids::id].toString() == stem.trackId)
                            {
                                currentIndex = index;
                                break;
                            }
                            ++index;
                        }
                        if (currentIndex < 0)
                            missingTrack = true;
                        else
                            stem.trackIndex = currentIndex;
                    }
                if (missingTrack)
                {
                    task.status = ExportQueueStatus::failed;
                    task.resultSummary = "A queued track was removed; add this stem job again";
                    ++preflightFailed;
                    continue;
                }
                task.status = ExportQueueStatus::running;
                task.resultSummary = "Rendering...";
                pending.push_back (std::move (snapshot));
            }
        if (pending.empty())
        {
            summary.failed = preflightFailed;
            summary.message = preflightFailed > 0
                ? "Queued stem jobs failed because their tracks were removed."
                : "The export queue has no pending jobs.";
            statusLabel.setText (summary.message, dontSendNotification);
            return summary;
        }

        summary.started = true;
        std::vector<juce::uint64> submittedIds;
        submittedIds.reserve (pending.size());
        for (const auto& task : pending) submittedIds.push_back (task.id);

        const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                : hostSampleRate;
        if (refuseRenderWhileRecording() || ! bakeWarpedClips())
        {
            summary.started = false;
            summary.message = statusLabel.getText();
            for (auto& task : exportQueue)
                if (task.status == ExportQueueStatus::running)
                {
                    task.status = ExportQueueStatus::pending;
                    task.resultSummary.clear();
                }
            return summary;
        }
        exporting.store (true);
        rebuildEngineState();
        ExportQueueJob job (engine, rate, hostBlockSize, std::move (pending),
            [this] (int target, bool tap) { setStemExportTarget (target, tap); });
        const bool finished = job.runThread();

        setStemExportTarget (-1, false);
        exporting.store (false);
        rebuildEngineState();
        engine.seekSeconds (0.0);

        // Jobs not represented by a completed result were interrupted and are
        // returned to Pending, so one Cancel never silently discards the rest.
        for (auto& task : exportQueue)
            if (task.status == ExportQueueStatus::running)
            {
                task.status = ExportQueueStatus::pending;
                task.resultSummary.clear();
            }

        int complete = 0, failed = preflightFailed;
        double highestPeak = -300.0;
        for (const auto& result : job.getResults())
            for (auto& task : exportQueue)
                if (task.id == result.id)
                {
                    task.status = result.failed ? ExportQueueStatus::failed
                                                : ExportQueueStatus::complete;
                    if (result.failed)
                    {
                        ++failed;
                        task.resultSummary = "Could not write one or more output files";
                    }
                    else
                    {
                        ++complete;
                        if (task.kind == ExportQueueKind::mix)
                        {
                            highestPeak = juce::jmax (highestPeak, result.truePeakDb);
                            task.resultSummary = std::isfinite (result.integratedLufs)
                                ? (String (result.integratedLufs, 1) + " LUFS, true peak "
                                   + String (result.truePeakDb, 1) + " dBTP")
                                : ("True peak " + String (result.truePeakDb, 1) + " dBTP");
                            if (result.companionFile != File())
                                task.resultSummary += "  +  " + result.companionFile.getFileName();
                        }
                        else
                            task.resultSummary = String (result.stemsWritten)
                                + (result.stemsWritten == 1 ? " stem file written" : " stem files written");
                    }
                    break;
                }

        int recovered = 0;
        for (const auto& task : exportQueue)
            if (task.status == ExportQueueStatus::pending
                && std::find (submittedIds.begin(), submittedIds.end(), task.id) != submittedIds.end())
                ++recovered;

        summary.cancelled = ! finished || job.wasCancelled();
        summary.completed = complete;
        summary.failed = failed;
        summary.recovered = recovered;
        if (summary.cancelled)
            summary.message = String (complete) + (complete == 1 ? " job completed; " : " jobs completed; ")
                            + String (recovered) + (recovered == 1 ? " job returned to Pending."
                                                                  : " jobs returned to Pending.");
        else if (failed > 0)
            summary.message = String (complete) + " queue jobs completed, " + String (failed) + " failed.";
        else
            summary.message = "Export queue complete: " + String (complete)
                            + (complete == 1 ? " job." : " jobs.");
        statusLabel.setText (summary.message, dontSendNotification);

        if (highestPeak > 0.0)
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Clipping in queued export",
                "A queued mix reached " + String (highestPeak, 1)
                    + " dBTP. Lower the master level or add a limiter, then export it again.");
        return summary;
    }

    void MainComponent::showHardwareBounceOptions()
    {
        if (engine.isRecording() || engine.isRealtimeBounceCapturing())
        {
            statusLabel.setText ("Stop recording before starting a hardware bounce.",
                                 dontSendNotification);
            return;
        }

        auto* device = deviceManager.getCurrentAudioDevice();
        const auto inputs = activeInputChannels();
        if (device == nullptr || inputs.empty())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "No hardware return",
                "Enable the interface input receiving your external processor in Settings > Audio.");
            return;
        }

        std::vector<HardwareReturnOption> choices;
        // Put stereo returns first: they are the usual external-mastering path.
        // Adjacent entries are adjacent in JUCE's compact active-input array,
        // even when other physical inputs are disabled.
        for (int i = 0; i + 1 < (int) inputs.size(); ++i)
            choices.push_back ({ inputs[(size_t) i].name + " + "
                                   + inputs[(size_t) i + 1].name + " (stereo)", i, 2 });
        for (int i = 0; i < (int) inputs.size(); ++i)
            choices.push_back ({ inputs[(size_t) i].name + " (mono)", i, 1 });

        double latencyMs = settings.getMeasuredLatencyMs (device->getName());
        if (latencyMs < 0.0)
            latencyMs = 1000.0 * (device->getInputLatencyInSamples()
                                  + device->getOutputLatencyInSamples())
                        / juce::jmax (1.0, device->getCurrentSampleRate());
        latencyMs = juce::jmax (0.0, latencyMs + settings.getRecordOffsetMs());

        const bool hasLoop = loopOnCache && loopEndCache > loopStartCache;
        double selFrom = 0.0, selTo = 0.0;
        const bool hasSelection = timeline.getSelectionSpan (selFrom, selTo);
        auto panel = std::make_unique<HardwareBouncePanel> (
            choices, hasLoop, hasSelection, device->getCurrentSampleRate(), latencyMs);
        auto* p = panel.get();
        Component::SafePointer<FloatingWindow> win (
            showFloating ("Hardware bounce", std::move (panel)));
        auto close = [win]() mutable
        {
            juce::MessageManager::callAsync ([win]() mutable
                { if (win != nullptr && win->onClose) win->onClose(); });
        };
        p->onCancel = close;
        p->onConfirm = [this, bounceChoices = std::move (choices), close]
                       (const HardwareBounceParams& params) mutable
        {
            const int index = juce::jlimit (0, (int) bounceChoices.size() - 1,
                                            params.returnOption);
            const auto choice = bounceChoices[(size_t) index];
            close();
            exportHardwareBounceInteractive (params, choice);
        };
    }

    void MainComponent::exportHardwareBounceInteractive (
        const HardwareBounceParams& params, HardwareReturnOption returnInput)
    {
        double selFrom = 0.0, selTo = 0.0;
        const bool selection = params.useSelection && timeline.getSelectionSpan (selFrom, selTo);
        const bool region = ! selection && params.useLoopRegion && loopOnCache
                            && loopEndCache > loopStartCache;
        const double start = selection ? selFrom : region ? loopStartCache : 0.0;
        const double content = selection ? selTo - selFrom
                             : region ? loopEndCache - loopStartCache
                                      : computeProjectLengthSeconds();
        if (content <= 0.0)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Nothing to bounce", "Add some clips to the timeline first.");
            return;
        }

        auto defaultFile = (projectFile != File()
                                ? projectFile.getParentDirectory().getChildFile (
                                      projectFile.getFileNameWithoutExtension() + " - Hardware")
                                : File::getSpecialLocation (File::userMusicDirectory)
                                      .getChildFile ("Dish Soap Hardware Bounce"))
                               .withFileExtension ("wav");
        chooser = std::make_unique<FileChooser> (
            "Write hardware bounce to...", defaultFile, "*.wav");
        launchChooser (FileBrowserComponent::saveMode
                                  | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
            [this, content, start, params, returnInput] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File())
                    return;
                if (! file.hasFileExtension ("wav"))
                    file = file.withFileExtension ("wav");

                auto* device = deviceManager.getCurrentAudioDevice();
                const auto active = activeInputChannels();
                if (device == nullptr
                    || returnInput.firstChannel + returnInput.numChannels > (int) active.size())
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Return unavailable",
                        "The audio device or active inputs changed. Reopen Hardware bounce and choose the return again.");
                    return;
                }

                const double rate = device->getCurrentSampleRate();
                double latencyMs = settings.getMeasuredLatencyMs (device->getName());
                if (latencyMs < 0.0)
                    latencyMs = 1000.0 * (device->getInputLatencyInSamples()
                                          + device->getOutputLatencyInSamples())
                                / juce::jmax (1.0, rate);
                latencyMs = juce::jmax (0.0, latencyMs + settings.getRecordOffsetMs());

                if (! prepareVocalRendersForExport()) return;
                const bool toneWasOn = tone.isEnabled();
                tone.setEnabled (false);
                engine.stopPreview();
                if (! bakeWarpedClips())
                {
                    tone.setEnabled (toneWasOn);
                    return;
                }
                rebuildEngineState();
                const auto projectMetadata = model.getProjectMetadata();
                RealtimeBounceJob job (
                    engine, rate, hostBlockSize, content, file,
                    returnInput.firstChannel, returnInput.numChannels,
                    start, params.tail, params.bitDepth, latencyMs / 1000.0,
                    { projectMetadata.title, projectMetadata.artist,
                      projectMetadata.isrc });
                const bool finished = job.runThread();
                tone.setEnabled (toneWasOn);
                updateMonitoring();
                rebuildEngineState();

                if (! finished || job.wasCancelled())
                    statusLabel.setText ("Hardware bounce cancelled.", dontSendNotification);
                else if (job.didOverflow())
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Hardware bounce failed",
                        "The return-input buffer overflowed; the incomplete file was removed.");
                else if (job.didFail())
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Hardware bounce failed",
                        "Couldn't capture the return to " + file.getFullPathName());
                else
                {
                    const double peak = job.getPeakDb();
                    statusLabel.setText (
                        "Hardware bounce -> " + file.getFileName() + "  (return peak "
                            + String (peak, 1) + " dBFS)", dontSendNotification);
                    if (peak >= 0.0)
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "Return clipped",
                            "The captured hardware return reached 0 dBFS. Lower the return level and bounce again.");
                }
            });
    }

    void MainComponent::exportMixInteractive (const ExportParams& requested, bool addToQueue,
                                              MixExportObserver observer)
    {
        auto report = [observer] (const juce::String& state, const juce::String& detail,
                                  const File& file = {}, std::optional<double> truePeak = {})
        {
            if (observer) observer ({ state, detail, file, truePeak });
        };
        auto params = requested;
        const auto projectMetadata = model.getProjectMetadata();
        params.metadata = { projectMetadata.title, projectMetadata.artist,
                            projectMetadata.isrc };

        // Range: the selected clips' span, the loop region, or the whole song -
        // in that order of specificity, each falling back if it is not valid.
        double selFrom = 0.0, selTo = 0.0;
        const bool selection = params.useSelection && timeline.getSelectionSpan (selFrom, selTo);
        const bool region = ! selection && params.useLoopRegion && loopOnCache
                            && loopEndCache > loopStartCache;
        const double start   = selection ? selFrom : region ? loopStartCache : 0.0;
        const double content = selection ? selTo - selFrom
                             : region    ? loopEndCache - loopStartCache
                                         : computeProjectLengthSeconds();
        if (content <= 0.0)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Nothing to export", "Add some clips to the timeline first.");
            report ("failed", "There is nothing to export in the chosen range.");
            return;
        }

        const auto ext = juce::String (exportFileExtension (params)).trimCharactersAtStart (".");
        auto defaultFile = (projectFile != File()
                                ? projectFile.getParentDirectory().getChildFile (
                                      projectFile.getFileNameWithoutExtension())
                                : File::getSpecialLocation (File::userMusicDirectory)
                                      .getChildFile ("Dish Soap Mix"))
                               .withFileExtension (ext);

        chooser = std::make_unique<FileChooser> (addToQueue ? "Queue mix export to..." : juce::String::fromUTF8 ("Export mix to…"), defaultFile,
                                                 exportFileFilter (params));
        launchChooser (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
            [this, content, start, params, addToQueue, report] (const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File())
                {
                    report ("cancelled", "The user closed the file chooser.");
                    return;
                }

                if (addToQueue)
                {
                    ExportQueueTask task;
                    task.id = nextExportQueueId++;
                    task.kind = ExportQueueKind::mix;
                    task.name = "Mix - " + file.getFileName();
                    task.destination = file;
                    task.params = params;
                    task.startSeconds = start;
                    task.contentSeconds = content;
                    exportQueue.push_back (std::move (task));
                    statusLabel.setText ("Added mix to export queue ("
                        + String ((int) std::count_if (exportQueue.begin(), exportQueue.end(),
                            [] (const auto& queued) { return queued.status == ExportQueueStatus::pending; }))
                        + " pending).", dontSendNotification);
                    report ("queued", "The user added the export to the export queue; it runs from there.", file);
                    return;
                }

                const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                        ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                        : hostSampleRate;

                // Make sure the engine snapshot is current, then hand the engine
                // to the offline renderer (audio thread goes silent meanwhile).
                // Bake first so tempo-followed audio exports with its selected mode
                // (not the live repitch).
                if (refuseRenderWhileRecording() || ! prepareVocalRendersForExport() || ! bakeWarpedClips())
                {
                    report ("failed", "Dish Soap could not prepare the export: " + statusLabel.getText());
                    return;
                }
                exporting.store (true);
                rebuildEngineState();

                MixExportJob job (engine, rate, hostBlockSize, content, file, params, start);
                const bool finished = job.runThread();   // modal progress dialog

                exporting.store (false);
                rebuildEngineState();   // release export-only resident clip windows
                engine.seekSeconds (0.0);

                if (! finished || job.wasCancelled())
                {
                    statusLabel.setText ("Export cancelled.", dontSendNotification);
                    report ("cancelled", "The user cancelled the export while it rendered.");
                }
                else if (job.didFail())
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "Export failed", "Couldn't write " + file.getFullPathName());
                    report ("failed", "The file could not be written.", file);
                }
                else
                {
                    const double tp = job.getTruePeakDb();
                    const double lufs = job.getIntegratedLufs();
                    const auto fmtLabel = exportFormatLabel (params);
                    const juce::String lufsPart = std::isfinite (lufs)
                        ? (juce::String (lufs, 1) + " LUFS, ") : juce::String();
                    const juce::String tailNote = job.didTailReachLimit()
                        ? " The automatic tail stopped at its 30 s limit: something was still "
                          "sounding after the song ended (for example noise from an effect)."
                        : juce::String();
                    report ("done", "Exported " + fmtLabel + "." + tailNote, file, tp);
                    juce::String msg = juce::String::fromUTF8 ("Exported mix → ") + file.getFileName()
                                     + "  (" + fmtLabel + ", " + lufsPart + "true peak "
                                     + juce::String (tp, 1) + " dBTP)";
                    if (auto extra = job.getCompanionFile(); extra != File())
                        msg += "  + " + extra.getFileName();
                    if (job.didTailReachLimit())
                        msg += juce::String::fromUTF8 ("  · tail cut at the 30 s limit (something kept sounding)");
                    statusLabel.setText (msg, dontSendNotification);
                    if (tp > 0.0)   // the file inter-sample-clips — warn
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "Clipping", "The mix exceeds 0 dBTP (true peak "
                            + juce::String (tp, 1) + " dBTP) and may distort. Lower the "
                            "master level or add a limiter, then re-export.");
                }
            });
    }

    // Freeze prints only the source/input/instrument/insert stage. Fader/pan,
    // their automation, sends, output routing, buses and Master stay live, so
    // the frozen track remains mixable and does not double-process downstream.
    // Original clips and inserts live in FreezeState and persist across save.
    void MainComponent::flattenTrack (juce::ValueTree track)
    {
        const int idx = model.tracks().indexOf (track);
        if (idx < 0)
            return;

        if (ProjectModel::isTrackFrozen (track))
        {
            model.undo.beginNewTransaction ("Unfreeze track");
            if (! model.unfreezeTrack (track))
            {
                statusLabel.setText ("Unfreeze failed; the frozen track was unchanged.",
                                     dontSendNotification);
                return;
            }
            rebuildEngineState();
            statusLabel.setText ("Unfroze \"" + track[ids::name].toString()
                                     + "\"; original clips and inserts restored.",
                                 dontSendNotification);
            return;
        }

        if (track.getChildWithName (ids::Clips).getNumChildren() == 0)
        {
            statusLabel.setText ("Track has no clips to flatten.", dontSendNotification);
            return;
        }

        const double content = computeProjectLengthSeconds();
        if (content <= 0.0)
        {
            statusLabel.setText (juce::String::fromUTF8 ("Nothing to flatten — track has no content."), dontSendNotification);
            return;
        }

        const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                : hostSampleRate;
        const double length = content;   // tail handled inside renderProject (TailMode)
        if (! prepareVocalRendersForExport()) return;

        auto dir = projectFile != File()
                       ? projectFile.getParentDirectory().getChildFile ("Bounces")
                       : File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Dish Soap Flattened");
        dir.createDirectory();
        auto wav = dir.getNonexistentChildFile (
            File::createLegalFileName (track[ids::name].toString() + " (flat)"), ".wav");

        const double resumePosition = engine.getPlayheadSeconds();
        const bool resumePlaying = engine.isPlaying();

        // Direct pre-fader tap: input stage + instrument/inserts, but no sends,
        // fader/pan, PDC padding, routed buses or Master processing.
        if (refuseRenderWhileRecording()) return;
        if (! bakeWarpedClips()) return;
        exporting.store (true);
        exportTapPreFader = true;
        std::vector<StemExportJob::Stem> one { { idx, wav, true } };
        StemExportJob job (engine, rate, hostBlockSize, length, std::move (one),
            [this] (int target, bool tap) { setStemExportTarget (target, tap); },
            0.0, TailMode::autoDetect);
        const bool finished = job.runThread();
        setStemExportTarget (-1, false);
        exportTapPreFader = false;
        exporting.store (false);
        rebuildEngineState();
        engine.seekSeconds (resumePosition);
        if (resumePlaying) engine.play();
        else               engine.stop();

        if (! finished || job.didFail() || ! wav.existsAsFile())
        {
            statusLabel.setText ("Flatten failed.", dontSendNotification);
            return;
        }

        auto sample = loadSampleWithProgress (
            "freeze-preview-" + wav.getFullPathName(), wav,
            "Preparing frozen audio");
        if (sample == nullptr)
        {
            wav.deleteFile();
            statusLabel.setText ("Freeze audio preparation was cancelled; the track was unchanged.",
                                 dontSendNotification);
            return;
        }
        const double renderedLength = sample != nullptr ? sample->lengthSeconds : length;

        model.undo.beginNewTransaction ("Freeze track");
        auto frozenClip = model.freezeTrackWithAudio (
            track, wav, renderedLength, 0.0);
        if (! frozenClip.isValid())
        {
            wav.deleteFile();
            statusLabel.setText ("Freeze placement failed; the original track was unchanged.",
                                 dontSendNotification);
            return;
        }

        // The preview key above isolated render measurements from project Source
        // ids. Publish the same immutable sample under the new Source as well so
        // snapshot construction remains lookup-only.
        samples.adopt (frozenClip[ids::contentRef].toString(), sample);

        rebuildEngineState();
        statusLabel.setText ("Froze \"" + track[ids::name].toString()
                                 + "\"; fader, sends and routing remain live.",
                             dontSendNotification);
    }

    // Consolidate: bake a time range of ONE audio track down to a single clip.
    // The MIDI equivalent is glueClips, which is a pure model operation - audio
    // cannot be, because the result only exists once it has been rendered.
    void MainComponent::consolidateSelection()
    {
        double from = 0.0, to = 0.0;
        if (! timeline.getSelectionSpan (from, to) || to <= from)
        {
            statusLabel.setText ("Select some clips to consolidate first.", dontSendNotification);
            return;
        }

        const int idx = timeline.getSelectedTrackIndex();
        auto track = model.tracks().getChild (idx);
        if (! track.isValid() || track[ids::kind].toString() != "audio")
        {
            statusLabel.setText ("Consolidate works on an audio track.", dontSendNotification);
            return;
        }

        // Everything the range touches goes, including the parts of clips that
        // only overlap it - the render already contains exactly those parts.
        int touched = 0;
        for (const auto clip : track.getChildWithName (ids::Clips))
        {
            const double s = model.clipStartSeconds (clip);
            if (s < to && s + model.clipLengthSeconds (clip) > from)
                ++touched;
        }
        if (touched == 0)
        {
            statusLabel.setText ("Nothing on this track in the selected range.", dontSendNotification);
            return;
        }

        if (! prepareVocalRendersForExport()) return;

        const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                : hostSampleRate;

        auto dir = projectFile != File()
                       ? projectFile.getParentDirectory().getChildFile ("Bounces")
                       : File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Dish Soap Flattened");
        dir.createDirectory();
        auto wav = dir.getNonexistentChildFile (
            File::createLegalFileName (track[ids::name].toString() + " (consolidated)"), ".wav");

        if (refuseRenderWhileRecording()) return;
        if (! bakeWarpedClips()) return;
        exporting.store (true);
        exportDryTrack = idx;
        std::vector<StemExportJob::Stem> one { { idx, wav } };
        // TailMode::none: the range is the range. A tail here would write audio
        // past the selection and the new clip would not line up with the old.
        StemExportJob job (engine, rate, hostBlockSize, to - from, std::move (one),
            [this] (int target, bool tap) { setStemExportTarget (target, tap); },
            from, TailMode::none);
        const bool finished = job.runThread();
        setStemExportTarget (-1, false);
        exportDryTrack  = -1;
        exporting.store (false);
        rebuildEngineState();
        engine.seekSeconds (0.0);

        if (! finished || job.didFail() || ! wav.existsAsFile())
        {
            statusLabel.setText ("Consolidate failed.", dontSendNotification);
            return;
        }

        auto consolidated = loadSampleWithProgress (
            "consolidate-preview-" + wav.getFullPathName(), wav,
            "Preparing consolidated audio");
        if (consolidated == nullptr)
        {
            wav.deleteFile();
            statusLabel.setText (
                "Consolidate audio preparation was cancelled; the original clips were unchanged.",
                dontSendNotification);
            return;
        }

        model.undo.beginNewTransaction ("Consolidate");
        const auto srcId = model.addAudioSource (wav);
        samples.adopt (srcId, consolidated);
        model.clearClipRange (track, from, to);
        model.addClip (track, srcId, from, to - from,
                       track[ids::name].toString() + " (consolidated)");

        rebuildEngineState();
        statusLabel.setText ("Consolidated " + String (touched)
                             + (touched == 1 ? " clip" : " clips") + " (Undo to restore).",
                             dontSendNotification);
    }

    // Bounce in place prints exactly the selected clips through their source
    // track's input stage, inserts, automation, fader and pan. It lands on a
    // clean audio track rather than back on the processed source track: putting
    // it there would run the channel chain twice and would not null against the
    // sound the user approved. Sends/downstream buses/master FX are excluded by
    // the direct post-track tap.
    void MainComponent::bounceSelectionInPlace()
    {
        auto selection = timeline.getSelectedClips();
        if (selection.isEmpty())
        {
            statusLabel.setText ("Select one or more clips to bounce first.",
                                 dontSendNotification);
            return;
        }
        if (engine.isRecording())
        {
            statusLabel.setText ("Finish recording before bouncing a selection.",
                                 dontSendNotification);
            return;
        }

        auto track = model.trackForClip (selection.getFirst());
        const int trackIndex = model.tracks().indexOf (track);
        if (trackIndex < 0
            || (track[ids::kind].toString() != "audio"
                && track[ids::kind].toString() != "midi"))
        {
            statusLabel.setText ("Bounce in place needs clips on one audio or MIDI track.",
                                 dontSendNotification);
            return;
        }

        double from = std::numeric_limits<double>::max();
        double to = 0.0;
        std::set<String> selectedIds;
        for (const auto& clip : selection)
        {
            if (! clip.isValid() || model.trackForClip (clip) != track)
            {
                statusLabel.setText ("Bounce in place cannot span multiple tracks.",
                                     dontSendNotification);
                return;
            }
            from = juce::jmin (from, model.clipStartSeconds (clip));
            to = juce::jmax (to, model.clipStartSeconds (clip)
                                 + model.clipLengthSeconds (clip));
            selectedIds.insert (clip[ids::id].toString());
        }
        if (to <= from || selectedIds.empty())
            return;

        if (! prepareVocalRendersForExport()) return;

        const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                : hostSampleRate;
        auto dir = projectFile != File()
                       ? projectFile.getParentDirectory().getChildFile ("Bounces")
                       : File::getSpecialLocation (File::userMusicDirectory)
                             .getChildFile ("Dish Soap Flattened");
        dir.createDirectory();
        auto wav = dir.getNonexistentChildFile (
            File::createLegalFileName (track[ids::name].toString() + " (bounce)"), ".wav");

        const double resumePosition = engine.getPlayheadSeconds();
        const bool resumePlaying = engine.isPlaying();
        if (refuseRenderWhileRecording()) return;
        if (! bakeWarpedClips()) return;
        exportClipFilterTrack = trackIndex;
        exportClipIds = selectedIds;
        exporting.store (true);
        rebuildEngineState();

        std::vector<StemExportJob::Stem> one { { trackIndex, wav, true } };
        StemExportJob job (engine, rate, hostBlockSize, to - from, std::move (one),
            [this] (int target, bool tap) { setStemExportTarget (target, tap); },
            from, TailMode::autoDetect);
        const bool finished = job.runThread();

        setStemExportTarget (-1, false);
        exportClipFilterTrack = -1;
        exportClipIds.clear();
        exporting.store (false);
        rebuildEngineState();
        engine.seekSeconds (resumePosition);
        if (resumePlaying) engine.play();
        else               engine.stop();

        if (! finished || job.didFail() || ! wav.existsAsFile())
        {
            wav.deleteFile();
            statusLabel.setText ("Bounce in place failed; the original clips were unchanged.",
                                 dontSendNotification);
            return;
        }

        auto rendered = loadSampleWithProgress (
            "bounce-preview-" + wav.getFullPathName(), wav,
            "Preparing bounced audio");
        if (rendered == nullptr)
        {
            wav.deleteFile();
            statusLabel.setText (
                "Bounce audio preparation was cancelled; the original clips were unchanged.",
                dontSendNotification);
            return;
        }
        const double renderedLength = rendered != nullptr ? rendered->lengthSeconds : to - from;
        if (renderedLength <= 0.0)
        {
            wav.deleteFile();
            statusLabel.setText ("Bounce produced no usable audio; the original clips were unchanged.",
                                 dontSendNotification);
            return;
        }

        model.undo.beginNewTransaction ("Bounce selection in place");
        auto bounced = model.replaceClipsWithBounce (
            selection, wav, from, renderedLength, 0.0);
        if (! bounced.isValid())
        {
            wav.deleteFile();
            statusLabel.setText ("The selection changed before the bounce could be placed.",
                                 dontSendNotification);
            return;
        }

        samples.adopt (bounced[ids::contentRef].toString(), rendered);

        timeline.selectOnlyClip (bounced);
        rebuildEngineState();
        statusLabel.setText (
            "Bounced " + String (selection.size())
                + (selection.size() == 1 ? " clip" : " clips")
                + " with channel processing to a new audio track (Undo to restore).",
            dontSendNotification);
    }

    void MainComponent::setStemExportTarget (int trackIndex, bool directTap)
    {
        engine.setExportTrackTap (directTap ? trackIndex : -1,
                                  directTap && exportTapPreFader);
        exportSoloTrack = trackIndex >= 0 && ! directTap ? trackIndex : -1;
        exportDirectTapTrack = trackIndex >= 0 && directTap ? trackIndex : -1;
        rebuildEngineState();
    }

    void MainComponent::exportStemsInteractive (const ExportParams& params, bool addToQueue)
    {
        double selFrom = 0.0, selTo = 0.0;
        const bool selection = params.useSelection && timeline.getSelectionSpan (selFrom, selTo);
        const bool region = ! selection && params.useLoopRegion && loopOnCache
                            && loopEndCache > loopStartCache;
        const double start   = selection ? selFrom : region ? loopStartCache : 0.0;
        const double content = selection ? selTo - selFrom
                             : region    ? loopEndCache - loopStartCache
                                         : computeProjectLengthSeconds();
        if (content <= 0.0)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                "Nothing to export", "Add some clips to the timeline first.");
            return;
        }

        chooser = std::make_unique<FileChooser> (addToQueue ? "Choose a folder for queued stems"
                                                            : "Choose a folder for the stems",
            projectFile != File() ? projectFile.getParentDirectory()
                                  : File::getSpecialLocation (File::userMusicDirectory));
        launchChooser (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
            [this, content, start, params, addToQueue] (const FileChooser& fc)
            {
                auto folder = fc.getResult();
                if (! folder.isDirectory())
                    return;

                const char* ext = exportFileExtension (params);
                std::vector<StemExportJob::Stem> stems;
                std::set<String> usedNames;
                const auto projectName = projectFile != File()
                    ? projectFile.getFileNameWithoutExtension() : String ("Dish Soap");
                for (const auto& choice : chooseStems (model.tracks(), params.stemGroup))
                {
                    const auto kind = choice.track[ids::kind].toString();
                    const auto kindLabel = kind == "midi" ? String ("MIDI")
                                         : kind == "return" ? String ("Return")
                                         : kind == "bus" ? String ("Bus") : String ("Audio");
                    auto name = formatStemName (params.stemNameTemplate, projectName,
                                                choice.track[ids::name].toString(), kindLabel,
                                                (int) stems.size() + 1);
                    const auto original = name;
                    for (int suffix = 2; usedNames.count (name.toLowerCase()) > 0; ++suffix)
                        name = original + " (" + String (suffix) + ")";
                    usedNames.insert (name.toLowerCase());
                    stems.push_back ({ choice.trackIndex, folder.getChildFile (name + ext), choice.bus,
                                       choice.track[ids::id].toString(), choice.onlyIfAudible });
                }

                if (stems.empty())
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                        "No stems", "No tracks match the selected stem group.");
                    return;
                }

                if (addToQueue)
                {
                    ExportQueueTask task;
                    task.id = nextExportQueueId++;
                    task.kind = ExportQueueKind::stems;
                    task.name = "Stems - " + folder.getFileName();
                    task.destination = folder;
                    task.params = params;
                    task.startSeconds = start;
                    task.contentSeconds = content;
                    task.stems = std::move (stems);
                    exportQueue.push_back (std::move (task));
                    statusLabel.setText ("Added stems to export queue ("
                        + String ((int) std::count_if (exportQueue.begin(), exportQueue.end(),
                            [] (const auto& queued) { return queued.status == ExportQueueStatus::pending; }))
                        + " pending).", dontSendNotification);
                    return;
                }

                const double rate = deviceManager.getCurrentAudioDevice() != nullptr
                                        ? deviceManager.getCurrentAudioDevice()->getCurrentSampleRate()
                                        : hostSampleRate;

                if (refuseRenderWhileRecording()) return;
                if (! prepareVocalRendersForExport()) return;
                if (! bakeWarpedClips()) return;   // selected warp mode in stems too
                exporting.store (true);
                StemExportJob job (engine, rate, hostBlockSize, content, std::move (stems),
                    [this] (int target, bool tap) { setStemExportTarget (target, tap); },
                    start, params.tail, params.bitDepth, params.flac, params.outRate,
                    params.ogg, params.oggQuality, params.dither,
                    params.aiff, params.mp3, params.mp3Kbps);
                const bool finished = job.runThread();

                setStemExportTarget (-1, false);
                exporting.store (false);
                rebuildEngineState();
                engine.seekSeconds (0.0);

                statusLabel.setText (! finished || job.didFail()
                                         ? juce::String ("Stem export cancelled / failed.")
                                     : job.getNumWritten() == 0
                                         ? juce::String ("No stems written: every track was silent.")
                                         : juce::String::fromUTF8 ("Exported stems → ") + folder.getFileName(),
                                     dontSendNotification);
            });
    }

    void MainComponent::openSettings()
    {
        auto panel = std::make_unique<SettingsPanel> (deviceManager, engine, settings, settings.getThemeId());
        panel->onThemeChange = [this] (int id)
        {
            applyThemeChoice (id);
        };
        panel->onOpenAbout = [this] { openAbout(); };
        panel->onAudioSettingsChanged = [this]
        {
            transportBar.setCountIn (settings.getCountInBars() > 0);
            updateMonitorRouting();
            updateCueRouting();
            rebuildEngineState();
        };
        panel->onSamplesFolderChange = [this]
        {
            browser.goToSamplesFolder();
            statusLabel.setText ("Samples folder updated.", juce::dontSendNotification);
        };
        panel->onAgentAccessChanged = [this] { applyAgentAccessSetting(); };
        panel->onUndoDepthChanged = [this] (int depth)
        {
            if (depth > 0)
                model.undo.setMaxNumberOfStoredUnits (depth * 4096, depth);
            else
                model.undo.setMaxNumberOfStoredUnits (ProjectModel::undoUnitsKept,
                                                      ProjectModel::undoStepsKept);
        };

        // Interface scale applies to the whole desktop scale factor, so every
        // window (including detached plugin editors) follows it.
        panel->onUiScaleChange = [] (double scale)
        {
            juce::Desktop::getInstance().setGlobalScaleFactor ((float) scale);
        };

        panel->onResetSettings = [this]
        {
            settings.resetAllToDefaults();
            applyAgentAccessSetting();   // back to Off: close the socket
            // Put the running app back in step with the wiped file rather than
            // leaving it showing values that no longer exist anywhere.
            juce::Desktop::getInstance().setGlobalScaleFactor ((float) settings.getUiScale());
            applyThemeChoice (settings.getThemeId());
            redockAllDockPanels();
            timeline.setFollowMode (TimelineView::FollowMode::off);
            engine.setCountInBars (settings.getCountInBars());
            transportBar.setCountIn (settings.getCountInBars() > 0);
            model.undo.setMaxNumberOfStoredUnits (ProjectModel::undoUnitsKept,
                                                  ProjectModel::undoStepsKept);
            updateMetronomeSettings();
            refreshMidiClockOutput();
            refreshMidiClockInput();
            refreshControlSurface();
            browser.goToSamplesFolder();
            updateMonitorRouting();
            updateCueRouting();
            statusLabel.setText ("Settings reset to defaults.", juce::dontSendNotification);
        };

        showFloating ("Settings", std::move (panel));
    }

    void MainComponent::openAbout()
    {
        auto panel = std::make_unique<AboutPanel>();
        if (panel->getWidth() <= 0) panel->setSize (440, 480);
        markPassiveForAgents (showFloating ("About Dish Soap DAW", std::move (panel)));
    }

    // Command palette: every menu command, searchable. The entries are walked
    // out of the SAME PopupMenus the toolbar button and the native menu bar
    // use, so a command cannot exist in one place and not the other.
    void MainComponent::toggleFullScreen()
    {
        if (auto* w = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()))
            w->setFullScreen (! w->isFullScreen());
    }

    void MainComponent::openCommandPalette()
    {
        std::vector<CommandPalette::Entry> entries;
        const auto names = TransportBar::menuNames();

        for (int m = 0; m < names.size(); ++m)
        {
            auto menu = transportBar.buildMenu (m);
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            {
                const auto& item = it.getItem();
                // Section headers and separators carry no id; disabled items
                // are listed but would do nothing, so they are skipped too.
                if (item.itemID == 0 || ! item.isEnabled || item.text.isEmpty())
                    continue;
                entries.push_back ({ names[m], item.text, item.itemID });
            }
        }

        // With a clip selected, its commands are listed too. They come from the
        // same menu the right-click and the selection bar use; their ids are
        // moved clear of the main menu's.
        static constexpr int clipCommandBase = 10000;
        if (const auto clip = timeline.primarySelectedClip(); clip.isValid())
        {
            auto menu = timeline.buildClipMenu (clip);
            for (juce::PopupMenu::MenuItemIterator it (menu, false); it.next();)
            {
                const auto& item = it.getItem();
                if (item.itemID == 0 || ! item.isEnabled || item.text.isEmpty())
                    continue;
                entries.push_back ({ "Clip", item.text, clipCommandBase + item.itemID });
            }
        }

        auto panel = std::make_unique<CommandPalette> (std::move (entries));
        auto* raw = panel.get();
        auto* win = showFloating ("Commands", std::move (panel));
        raw->onRun   = [this] (int id)
        {
            if (id >= clipCommandBase)
                timeline.performClipCommand (id - clipCommandBase, timeline.primarySelectedClip());
            else
                transportBar.handleMenuResult (id);
        };
        raw->onClose = [this, win] { if (win != nullptr) closeFloating (win); };
    }

    void MainComponent::openShortcuts()
    {
        markPassiveForAgents (showFloating ("Keyboard shortcuts", std::make_unique<KeyboardShortcutsPanel>()));
    }

    void MainComponent::openGuidedTour()
    {
        if (guidedTour != nullptr)
        {
            guidedTour->toFront (true);
            return;
        }

        if (distractionFree)
            toggleDistractionFree();
        setView (ShellView::arrange);
        if (! isDockPanelDetached (0))
            setBottomTab (0);

        using Step = GuidedTourOverlay::Step;
        std::vector<Step> steps {
            { &transportBar,  "Transport and project controls",
              "Play, record, loop and tempo stay here in every workspace. The level and load indicators keep recording health visible; hover the load readout for the audio device, sample rate and buffer." },
            { &rail,          "Menu, workspaces and panels",
              "The main menu is at the top. Arrange builds the song, Mix gives channels more room, and Edit expands the MIDI editor; your project keeps playing when you switch. Sounds and Devices open the panel beside it." },
            { &browser,       "Find sounds quickly",
              "Browse and preview audio here, then drag it onto a track. Press Sounds on the rail to close this panel or bring it back." },
            { &timeline,      "Build the arrangement",
              "Clips, automation, comp takes and tempo-aware editing live on the timeline. The bar above it holds the edit tools, snap, follow and zoom." },
            { &mixer,         "The bottom dock stays useful",
              "Switch the dock between the Mixer, the MIDI editor and the Dumpster, or show two side by side with Split. Messages about what just happened appear briefly above it. You can restart this tour any time from Menu > Help > Guided tour." }
        };

        guidedTour = std::make_unique<GuidedTourOverlay> (std::move (steps));
        auto* overlay = guidedTour.get();
        overlay->onFinished = [safe = Component::SafePointer<MainComponent> (this)] (bool)
        {
            if (safe == nullptr) return;
            safe->settings.setHasSeenGuidedTour (true);
            // The callback runs inside a tour button/key handler. Retire the
            // overlay after that handler unwinds instead of deleting it from
            // inside one of its own member functions.
            MessageManager::callAsync ([safe]
            {
                if (safe == nullptr) return;
                safe->guidedTour.reset();
                safe->grabKeyboardFocus();
            });
        };
        addAndMakeVisible (*overlay);
        overlay->setBounds (getLocalBounds());
        overlay->toFront (true);
        overlay->grabKeyboardFocus();
    }

    void MainComponent::maybeOpenFirstRunTour()
    {
        if (settings.getHasSeenGuidedTour() || guidedTour != nullptr)
            return;

        // Do not compete with boot, recovery, the template chooser, or another
        // panel. Retrying also handles the welcome window's fade/async close.
        if (splash != nullptr || Component::getCurrentlyModalComponent() != nullptr
            || ! floatingWindows.empty())
        {
            Timer::callAfterDelay (300, [safe = Component::SafePointer<MainComponent> (this)]
            {
                if (safe != nullptr) safe->maybeOpenFirstRunTour();
            });
            return;
        }
        openGuidedTour();
    }

    // First run: the starting points sit over the empty timeline until one is
    // chosen, the cross is pressed, or the person simply starts working.
    void MainComponent::showStartCards()
    {
        startCards = std::make_unique<StartCards>();
        startCards->onChoose = [this] (juce::String templateId)
        {
            startNewProjectFromTemplate (templateId);   // nothing to lose: the project is untouched
            dismissStartCards (true);
        };
        startCards->onDismiss = [this] { dismissStartCards (true); };
        addAndMakeVisible (*startCards);
        positionStartCards (shellLayout());

        // A window too small to lay the cards over the lanes still gets the
        // choice, as the New Project dialog.
        if (! startCards->isVisible())
        {
            startCards.reset();
            openWelcome();
        }
    }

    void MainComponent::dismissStartCards (bool thenTour)
    {
        if (startCards == nullptr || startCardsLeaving)
            return;
        startCardsLeaving = true;
        // Not inside its own button's handler: let that unwind first.
        juce::MessageManager::callAsync (
            [safe = Component::SafePointer<MainComponent> (this), thenTour]
            {
                if (safe == nullptr) return;
                safe->startCards.reset();
                safe->startCardsLeaving = false;
                if (thenTour)
                    safe->maybeOpenFirstRunTour();
            });
    }

    void MainComponent::positionStartCards (const ShellLayout::Result& layout)
    {
        if (startCards == nullptr)
            return;
        // Over the lanes: right of the track headers, under the ruler and the
        // chords lane, above the overview strip. Arrange only.
        auto lanes = toRect (layout.timeline)
                         .withTrimmedLeft (theme::metrics::trackHeader)
                         .withTrimmedTop (theme::metrics::ruler + theme::metrics::chordLane)
                         .withTrimmedBottom (TimelineView::navigationStripHeight)
                         .reduced (s::md, s::sm);
        const int width = juce::jmin (lanes.getWidth(), 880);
        const int height = StartCards::heightFor (width);
        const bool fits = ! layout.timeline.isEmpty() && width >= 200 && height <= lanes.getHeight();
        startCards->setVisible (fits);
        if (fits)
        {
            startCards->setBounds (lanes.getCentreX() - width / 2, lanes.getY(), width, height);
            startCards->toFront (false);
        }
    }

    void MainComponent::openWelcome()
    {
        auto panel = std::make_unique<WelcomePanel>();
        if (panel->getWidth() <= 0) panel->setSize (520, 360);
        auto* p   = panel.get();
        Component::SafePointer<FloatingWindow> win (showFloating ("New Project", std::move (panel)));
        if (win != nullptr)
            win->onClose = [safe = Component::SafePointer<MainComponent> (this),
                            raw = win.getComponent()]
            {
                // closeFloating() destroys the window, and with it this lambda
                // and its captures. Copy them to the stack before closing.
                const auto owner = safe;
                auto* const window = raw;
                if (owner == nullptr || window == nullptr) return;
                owner->closeFloating (window);
                owner->maybeOpenFirstRunTour();
            };
        p->onChoose = [this, win] (juce::String templateId) mutable
        {
            Component::SafePointer<MainComponent> safe (this);
            confirmDiscardChanges (
                [safe, win, templateId]() mutable
                {
                    if (safe == nullptr) return;
                    safe->startNewProjectFromTemplate (templateId);
                    // Defer the close so we don't delete the panel inside its own handler.
                    juce::MessageManager::callAsync ([win]() mutable
                    {
                        if (win != nullptr && win->onClose)
                            win->onClose();
                    });
                },
                "Save your changes before starting a new project?");
        };
    }

    void MainComponent::startNewProjectFromTemplate (const juce::String& templateId)
    {
        engine.stop();
        model.newFromTemplate (templateId);
        resetUiAfterDocumentReplacement();
        vocalRenderCache.clear();
        projectFile = File();
        engine.seekSeconds (0.0);
        refreshAbletonLink();
        syncInspectorToSelection (true);
        rebuildEngineState();
        setDirty (false);
        markSavePoint();
    }

    void MainComponent::openAudioSettings()
    {
        auto panel = std::make_unique<AudioSettingsPanel> (deviceManager, engine, settings);
        panel->onRecordingSettingsChanged = [this] { rebuildEngineState(); };
        panel->onCueSettingsChanged = [this] { updateCueRouting(); };
        panel->onMonitorSettingsChanged = [this]
        {
            updateMonitorRouting();
            updateCueRouting();
        };
        panel->setSize (500, 864);
        showFloating ("Audio Settings", std::move (panel));
    }

    void MainComponent::updateStatusText()
    {
        String text;

        if (auto* device = deviceManager.getCurrentAudioDevice())
        {
            const auto dot = String::fromUTF8 (" \xC2\xB7 ");   // " · " (UTF-8, not a raw char literal)
            text << device->getName()
                 << dot << String (device->getCurrentSampleRate() / 1000.0, 1) << " kHz"
                 << dot << device->getCurrentBufferSizeSamples() << " smp";
        }
        else
        {
            text = "No audio device";
        }

        int clipCount = 0;
        for (const auto track : model.tracks())
            clipCount += track.getChildWithName (ids::Clips).getNumChildren();

        text << "    |    " << model.tracks().getNumChildren() << " track(s), "
             << clipCount << " clip(s)";

        if (projectFile != File())
            text << "    |    " << projectFile.getFileName();

        // Not news: it is what the last-message readers fall back to, and the
        // device part of it is in the load readout's details.
        statusLabel.setTextQuietly (text);
    }

    // ── Layout / paint ──────────────────────────────────────────────────────────
    void MainComponent::paint (Graphics& g)
    {
        theme::chrome::windowBackground (g, getLocalBounds().toFloat());
    }

    ShellLayout::Result MainComponent::shellLayout() const
    {
        const int preferred = SidebarLayout::preferredColumnWidth (browserW, inspectorOpen, inspectorW);

        ShellLayout::Input in;
        in.width  = getWidth();
        in.height = getHeight();
        in.view   = static_cast<int> (currentView);
        in.sidePanelOpen  = preferred > 0;
        in.sidePanelWidth = preferred;
        in.distractionFree = distractionFree;
        in.everyDockPanelDetached = ! hasDockedPanel();
        in.dockCollapsed = dockCollapsed;
        in.dockHeight = dockH;
        in.minimumDockHeight = mixer_layout::minimumDockHeight (
            (dockSplit || bottomTab == 0) && ! isDockPanelDetached (0));
        return ShellLayout::compute (in);
    }

    juce::Rectangle<int> MainComponent::floatingArea() const
    {
        return toRect (shellLayout().body);
    }

    void MainComponent::syncRail()
    {
        const bool panelHere = SidebarLayout::belongsToView (static_cast<int> (currentView))
                               && ! distractionFree;
        rail.setView (static_cast<int> (currentView));
        rail.setSidePanelEnabled (panelHere);
        rail.setSidePanel (! panelHere ? -1 : inspectorOpen ? 1 : browserW > 0 ? 0 : -1);
        rail.setKeysOn (qwertyMode);
    }

    void MainComponent::toggleSidePanel (int which)
    {
        if (which == 0)
        {
            if (! inspectorOpen && browserW > 0)
            {
                browserWPrev = browserW;   // Sounds was showing: close the panel
                browserW = 0;
            }
            else
            {
                inspectorOpen = false;
                if (browserW <= 0)
                    browserW = browserWPrev > 0 ? browserWPrev : mx::sidePanel;
            }
        }
        else if (inspectorOpen)
        {
            inspectorOpen = false;         // Devices was showing: close the panel
            if (browserW > 0)
            {
                browserWPrev = browserW;
                browserW = 0;
            }
        }
        else
        {
            inspectorOpen = true;
        }

        settings.setInspectorOpen (inspectorOpen);
        savePanelSizes();
        updateShellVisibility();
        resized();
    }

    void MainComponent::keepSidePanelAboveWorkspace()
    {
        // Re-docking a panel adds it back on top of everything; put the work
        // surfaces and the dock's controls back underneath the side panel.
        browser.toBehind (&inspector);
        for (auto* surface : { static_cast<juce::Component*> (&timeline), static_cast<juce::Component*> (&timelineToolbar),
                               static_cast<juce::Component*> (&mixer),
                               static_cast<juce::Component*> (&editor), static_cast<juce::Component*> (&launcher),
                               static_cast<juce::Component*> (&dockTabs), static_cast<juce::Component*> (&dockSplitButton),
                               static_cast<juce::Component*> (&dockPanelsButton), static_cast<juce::Component*> (&dockCollapseButton),
                               static_cast<juce::Component*> (&dockResizer),
                               static_cast<juce::Component*> (&dockSplitResizer),
                               static_cast<juce::Component*> (&selectionBar) })   // last: it floats over the timeline
            if (surface->getParentComponent() == this)
                surface->toBehind (&browser);
    }

    void MainComponent::positionToast (const ShellLayout::Result& layout)
    {
        if (! toast.isShowing())
            return;

        // Along the bottom of the timeline in Arrange, so it sits above the
        // dock rather than over the mixer's buttons; along the bottom of the
        // workspace in Mix and Edit.
        const auto area = toRect (layout.timeline.isEmpty() ? layout.workspace : layout.timeline);
        const int widest = juce::jmax (160, area.getWidth() - 2 * s::lg);
        const int width = juce::jlimit (160, widest, toast.preferredWidth());
        toast.setBounds (area.getCentreX() - width / 2,
                         area.getBottom() - ToastOverlay::height - s::sm,
                         width, ToastOverlay::height);
    }

    void MainComponent::refreshSelectionBar()
    {
        const bool arranging = currentView == ShellView::arrange && ! distractionFree;
        const auto clip = arranging ? timeline.primarySelectedClip() : ValueTree();
        double from = 0.0, to = 0.0;
        const bool range = arranging && ! clip.isValid() && timeline.hasTimeRange()
                           && timeline.getSelectionSpan (from, to);

        // Only touch the bar when what it should say has changed: this runs on
        // the UI timer.
        String showing;
        if (clip.isValid())
        {
            const auto name = clip[ids::name].toString();
            const int count = timeline.getSelectedClips().size();
            const bool canSplit = timeline.canSplitClipAtPlayhead (clip);
            const bool muted = ProjectModel::getClipMuted (clip);
            showing = "clip|" + name + "|" + String (count) + (canSplit ? "|split" : "|") + (muted ? "|muted" : "|");
            if (showing != selectionBarShowing)
                selectionBar.showClip (name, count, canSplit, muted);
        }
        else if (range)
        {
            const auto text = "Time range " + String (from, 2) + String::fromUTF8 (" \xe2\x80\x93 ")
                              + String (to, 2) + " s";
            showing = "range|" + text;
            if (showing != selectionBarShowing)
                selectionBar.showTimeRange (text);
        }

        const bool changed = showing != selectionBarShowing;
        selectionBarShowing = showing;
        selectionBar.setVisible (showing.isNotEmpty());
        if (changed && showing.isNotEmpty())
            positionSelectionBar (shellLayout());
    }

    void MainComponent::positionSelectionBar (const ShellLayout::Result& layout)
    {
        if (! selectionBar.isVisible() || layout.timeline.isEmpty())
            return;

        // Centred over the timeline, above its overview strip and clear of
        // where a status toast appears.
        const auto area = toRect (layout.timeline);
        const int width = juce::jmin (selectionBar.preferredWidth(), juce::jmax (0, area.getWidth() - 2 * s::lg));
        const int bottom = area.getBottom() - TimelineView::navigationStripHeight
                           - ToastOverlay::height;
        selectionBar.setBounds (area.getCentreX() - width / 2, bottom - SelectionActionBar::height,
                                width, SelectionActionBar::height);
    }

    void MainComponent::resized()
    {
        const auto layout = shellLayout();
        syncRail();

        // Scaling changes logical bounds without recreating open panels.
        // Refit before the Mix/Edit early returns as well as in Arrange.
        const auto floating = toRect (layout.body);
        for (auto& window : floatingWindows)
            window->constrainToArea (floating);
        for (auto& [nodeId, window] : pluginWindows)
            if (! window->isOnDesktop())
            {
                window->constrainToArea (floating);
                window->setBounds (window->getBounds().constrainedWithin (floating));
            }

        // Boot splash covers the whole window and stays on top.
        if (splash != nullptr)
        {
            splash->setBounds (getLocalBounds());
            splash->toFront (false);
        }
        if (guidedTour != nullptr)
        {
            guidedTour->setBounds (getLocalBounds());
            if (splash == nullptr)
                guidedTour->toFront (false);
        }

        rail.setBounds (toRect (layout.rail));
        transportBar.setBounds (toRect (layout.topBar));
        positionToast (layout);

        // Sounds and Devices share one panel; only one of them is showing.
        const auto side = toRect (layout.sidePanel);
        inspector.setBounds (side);
        browser.setBounds (side);
        browserResizer.setBounds (toRect (layout.sideResizer));

        // Edit and Mix give the whole workspace to one panel.
        const auto workspace = toRect (layout.workspace);
        if (currentView == ShellView::edit) { editor.setBounds (workspace); return; }
        if (currentView == ShellView::mix)  { mixer.setBounds (workspace); return; }

        timelineToolbar.setBounds (toRect (layout.toolbar));
        timeline.setBounds (toRect (layout.timeline));
        positionSelectionBar (layout);
        positionStartCards (layout);
        if (distractionFree)
            return;   // no dock, no tabs: the arrangement gets it all

        // The divider above the dock is what you drag to resize it. It reaches a
        // few pixels into the bar's clear top edge so it is easier to take hold of.
        dockResizer.setBounds (toRect (layout.dockResizer).withBottom (layout.dockResizer.bottom() + 4));

        // Dock bar: tabs on the left; split, detach and collapse on the right.
        // They stay reachable when every panel is detached or the dock is folded.
        auto tabRow = toRect (layout.dockBar).reduced (s::sm, 0);
        auto centred = [] (juce::Rectangle<int> area)
        {
            return area.withSizeKeepingCentre (area.getWidth(), mx::control);
        };
        dockCollapseButton.setBounds (centred (tabRow.removeFromRight (mx::control)));
        tabRow.removeFromRight (s::xs);
        dockPanelsButton.setBounds (centred (tabRow.removeFromRight (dockPanelsButton.preferredWidth())));
        tabRow.removeFromRight (s::xs);
        dockSplitButton.setBounds (centred (tabRow.removeFromRight (dockSplitButton.preferredWidth())));
        tabRow.removeFromRight (s::sm);
        const bool split = dockSplit;   // arrange is guaranteed here
        if (! split)
            dockTabs.setBounds (centred (tabRow.removeFromLeft (
                juce::jmin (tabRow.getWidth(), dockTabs.preferredWidth (112)))));

        auto bottom = toRect (layout.dockBody);
        if (bottom.isEmpty())
            return;

        lastDockBodyW = bottom.getWidth();
        if (split)
        {
            // Mixer (left) | divider | editor (right).
            if (dockMixerW < 0) dockMixerW = bottom.getWidth() / 2;
            const int mw = juce::jlimit (160, juce::jmax (160, bottom.getWidth() - 160), dockMixerW);
            mixer.setBounds (bottom.removeFromLeft (mw));
            dockSplitResizer.setBounds (bottom.removeFromLeft (mx::resizer));
            editor.setBounds (bottom);
        }
        else
        {
            mixer.setBounds (bottom);    // only the selected tab is visible
            editor.setBounds (bottom);
            launcher.setBounds (bottom);
        }
    }
}
