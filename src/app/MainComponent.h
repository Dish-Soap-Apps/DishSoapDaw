#pragma once

#include "core/LinuxRealtime.h"
#include <juce_audio_utils/juce_audio_utils.h>

#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "model/ProjectModel.h"
#include "model/ControlSurface.h"
#include "io/SampleCache.h"
#include "io/VocalPlaybackCache.h"
#include "io/TakeRecorder.h"
#include "io/ProjectMedia.h"
#include "io/MixExporter.h"
#include "io/StemSelection.h"
#include "io/MidiExport.h"
#include "io/DawProject.h"
#include "io/MidiClockOutput.h"
#include "io/ExternalMidiOutput.h"
#include "io/AbletonLinkSync.h"
#include "engine/PlaybackEngine.h"
#include "engine/ToneEngine.h"
#include "settings/AppSettings.h"
#include "hosting/PluginHost.h"
#include "hosting/NativeProcessorRuntime.h"
#include "hosting/PluginChangeWatchers.h"
#include "hosting/PluginSandboxRecovery.h"
#include "hosting/PluginStateChange.h"
#include "ui/PluginWindow.h"
#include "ui/ComputerKeyboardPlayer.h"
#include "ui/DesktopWindowOwnership.h"
#include "ui/FloatingWindow.h"
#include "ui/SplashScreen.h"
#include "ui/GuidedTourOverlay.h"
#include "ui/DetachedDockWindow.h"
#include "FeedbackReport.h"
#include "ui/DockPanelState.h"
#include "ui/TransportBar.h"
#include "ui/TimelineView.h"
#include "ui/MixerView.h"
#include "ui/BrowserPanel.h"
#include "ui/SliceEditor.h"
#include "ui/LauncherPanel.h"
#include "ui/EditorPanel.h"
#include "ui/VocalPitchEditorComponent.h"
#include "ui/TrackInspector.h"
#include "ui/SegmentedControl.h"
#include "ui/StatusLine.h"
#include "ui/ShellLayout.h"
#include "ui/ShellRail.h"
#include "ui/ToastOverlay.h"
#include "ui/TimelineToolbar.h"
#include "ui/SelectionActionBar.h"
#include "ui/StartCards.h"
#include "ui/DragHandle.h"
#include "dsp/StretchRender.h"

namespace dishsoap
{
    struct HardwareBounceParams;
    struct HardwareReturnOption;
    namespace autosampler { struct Settings; }
    namespace plugin_sandbox { class Process; }

    // The app's root component — and the *only* place where model, engine and
    // UI meet. The flow (docs/ARCHITECTURE.md architecture):
    //
    //   model change (any source: UI action, undo, project load)
    //     → ValueTree listener fires → AsyncUpdater coalesces a burst of
    //       callbacks into ONE rebuild → a fresh EngineState snapshot is
    //       published to the audio thread, lock-free.
    //
    // The engine never reads the model; the UI never touches audio. Each side
    // sees only snapshots/atomics.
    // DragAndDropContainer makes this the arena for in-app drags: browser
    // files and tray clips travel through it onto the timeline.
    class MainComponent : public juce::AudioAppComponent,
                          public juce::DragAndDropContainer,
                          private juce::ValueTree::Listener,
                          private juce::AsyncUpdater,
                          private juce::Timer,
                          private juce::MidiKeyboardState::Listener,
                          private juce::MidiInputCallback,
                          private juce::ChangeListener
    {
    public:
        explicit MainComponent (bool startupSmoke = false);
        ~MainComponent() override;

        // ── Audio thread ──────────────────────────────────────────────────────
        void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override;
        void getNextAudioBlock (const juce::AudioSourceChannelInfo&) override;
        void releaseResources() override;

        // ── Message thread ────────────────────────────────────────────────────
        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        bool keyStateChanged (bool isKeyDown) override;   // QWERTY musical keyboard

        // ── Unsaved-changes safety (queried by the app shell on quit) ─────────
        bool hasUnsavedChanges() const             { return projectDirty || engine.isRecording(); }

        // The native menu bar (macOS) drives the SAME menu definitions as the
        // in-toolbar Menu button, so the two can never offer different things.
        TransportBar& getTransportBar()            { return transportBar; }
        void confirmQuit (std::function<void()> quitNow);   // Save / Don't Save / Cancel
        // Save / Don't Save / Cancel in front of anything that discards unsaved
        // work; runs `proceed` when it is safe. Clean projects skip the prompt.
        void confirmDiscardChanges (std::function<void()> proceed,
                                    const juce::String& question);

        // Called by the main window whenever it comes to the front. The window
        // manager keeps popped-out plug-in windows above it (they are its tool
        // windows); this brings JUCE's own window order back in line, so drags
        // and clicks over a plug-in window reach it rather than the main
        // window beneath.
        void keepPluginWindowsAboveMainWindow();

    private:
        const bool startupSmokeMode;

        // Model → engine. Dirty state follows the edit itself, not a later
        // coalesced rebuild that might also contain a new post-save edit.
        void rebuildEngineState();
        // Monitoring depends on the model (what is armed) AND on the transport
        // (auto-input), so it cannot live only in rebuildEngineState - the
        // timer refreshes it too.
        void updateMonitoring();
        std::vector<MixerView::InputChannelInfo> activeInputChannels() const;
        int compactInputChannel (int physicalChannel) const;
        // Maps the saved physical cue pair to its position in JUCE's compact
        // active-output callback array. -1 means the main-output fallback.
        void updateCueRouting();
        void updateMetronomeSettings();
        void detectTempoFromClip (juce::ValueTree clip);
        // Resolves this interface's speaker/headphone profile to the compact
        // callback array and applies its fixed reference attenuation.
        void updateMonitorRouting();
        void attachPluginParamWatchers (const juce::String& nodeId,
                                        juce::AudioProcessor&);
        // After a UI insert: load it now and, if its MIDI buses say it belongs
        // in the other effect slot, re-insert it there (same undo step).
        void settleNewPluginPlacement (juce::ValueTree pluginNode);
        void drainPluginParameterAutomation();
        void handleAsyncUpdate() override
        {
            settleSavePoint();
            rebuildEngineState();
        }
        void modelChanged()
        {
            // An undo or redo can walk back to exactly what was saved; that is
            // checked once it has finished (settleSavePoint).
            if (model.undo.isPerformingUndoRedo())
                savePointCheckPending = true;
            if (! projectDirty) setDirty (true, true);
            triggerAsyncUpdate();
        }

        // Dirty flag + window title ("Name* - Dish Soap"). A change that is
        // not a model edit (a plug-in's own state, say) passes fromModel false.
        bool projectDirty = false;
        void setDirty (bool, bool fromModel = false);

        // Undoing back to the save point leaves nothing to save. Recognised
        // by comparing the project with a copy taken when it was saved or
        // opened, and only while every change since came through the model
        // (anything else could differ without the project tree showing it).
        juce::ValueTree savePointState;
        bool changedOutsideModelSinceSave = false;
        bool savePointCheckPending = false;
        void markSavePoint();
        void settleSavePoint();
        void refreshWindowTitle();
        void parentHierarchyChanged() override     { refreshWindowTitle(); }

        // Autosave + crash recovery: while dirty, snapshot the project to a
        // sidecar every few minutes; a clean save/quit removes it, so a
        // sidecar found on the next launch means we crashed with edits.
        juce::File autosaveFile();                 // sibling of the project, or app-data for untitled
        void doAutosave();
        void offerStartupRecovery();               // untitled sidecar from a crashed session
        juce::File   autosaveWritten;              // the sidecar this session wrote (deleted on clean exit)
        juce::uint32 lastAutosaveMs = 0;
        static constexpr juce::uint32 autosaveIntervalMs = 150000;   // 2.5 min

        void openProjectFile (const juce::File&);  // load + reset dirty/title (shared by open + recovery)
        void resetCaptureStateForDocumentReplacement();
        void resetUiAfterDocumentReplacement();
        void storeSessionStateInModel (const juce::File& projectFileBeingWritten);
        void warnAboutMissingAudio();
        void locateMissingAudio();      // relink flow: pick a folder, match by name              // list audio Sources whose files are gone
        void locateMissingAudioFile();  // explicitly choose one Source and its replacement
        void archiveUnusedProjectMedia(); // recoverably move unreferenced project-owned audio
        void editProjectMetadata();       // title/artist/ISRC used by delivery exports
        void saveVersionSnapshot();       // named current-state restore point
        void openVersionSnapshot();
        void chooseVersionSnapshot();     // picker after the unsaved-work decision

        // ── Dish Soap Audio round-trip ────────────────────────────────────────
        // Copy the clip's region to a fresh Edits file, repoint the clip (one
        // undo), open it in the bundled editor, and watch for saves: an mtime
        // change reloads the sample + thumbnail + engine automatically.
        void sendClipToAudioEditor (juce::ValueTree clip);
        juce::File findAudioEditorBinary();
        void pollExternalEdits();
        struct ExternalEdit { juce::String sourceId; juce::File file; juce::Time mtime; };
        std::vector<ExternalEdit> externalEdits;
        juce::ChildProcess audioEditorProcess;
        int externalPollCounter = 0;

        // Tempo-follow warp (hybrid): while the BPM is changing, audio clips ride
        // the cheap repitch path (in rebuildEngineState); once the tempo SETTLES
        // we bake each follow-tempo clip with its selected algorithm into
        // warpCache and rebuild so the engine plays the finished buffer.
        //
        // The bake is split so the heavy DSP runs OFF the UI thread (playback
        // stays on repitch meanwhile, so tempo changes feel instant): gather the
        // work on the message thread, stretch on a background pool, then install
        // the results back on the message thread. A generation counter discards
        // any bake a newer tempo change has superseded.
        struct WarpRequest
        {
            juce::String key;
            std::shared_ptr<const LoadedSample> source;
            int    startSamp = 0, spanSamp = 0;
            double srcRate = 0.0;
            std::vector<dsp::WarpAnchor> anchors;
            dsp::StretchMode mode = dsp::StretchMode::poly;
        };
        struct WarpPlan
        {
            std::vector<dsp::WarpAnchor> anchors;
            double sourceSpanSeconds = 0.0;
            double outputSpanSeconds = 0.0;
            bool needsWarp = false;
        };
        WarpPlan warpPlanForClip (const juce::ValueTree& clip,
                                  const juce::ValueTree& source) const;
        std::vector<WarpRequest> gatherWarpRequests();         // message thread
        static std::map<juce::String, std::shared_ptr<const LoadedSample>>
            bakeRequests (const std::vector<WarpRequest>&);     // any thread (pure DSP)
        bool bakeWarpedClips();       // synchronous — used before offline export
        void startWarpBake();         // async — used when the tempo settles
        static juce::String warpKey (const juce::String& sourceId, double offsetSec,
                                     const std::vector<dsp::WarpAnchor>& anchors,
                                     dsp::StretchMode mode);

        // Per-clip warp state for the timeline badge: 0 = not warping, 1 = live
        // repitch (bake still catching up), 2 = baked/ready. Cheap:
        // reads model properties + probes warpCache, no sample load.
        enum class WarpStatus { none = 0, live = 1, baked = 2 };
        WarpStatus warpStatusForClip (const juce::ValueTree& clip);

        std::map<juce::String, std::shared_ptr<const LoadedSample>> warpCache;
        vocal_playback::Cache vocalRenderCache;
        bool prepareVocalRendersForExport();
        juce::String lastVocalRenderStatus;
        void invalidateVocalRendersForSource (const juce::String& sourceId);
        std::shared_ptr<std::atomic<int>> warpGen { std::make_shared<std::atomic<int>> (0) };
        bool         warpBakePending = false;
        juce::uint32 lastTempoEditMs = 0;
        juce::ThreadPool warpPool { 1 };   // one background worker for warp bakes
        juce::ThreadPool tempoAnalysisPool { 1 };

        // Coalesce bursts of model callbacks (e.g. one undo step touching many
        // nodes) into a single rebuild on the next message-loop pass.
        void valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& id) override
        {
            // A change to a warp-affecting property (manual stretch, follow toggle)
            // schedules a debounced background re-bake, just like a tempo change.
            if (id == ids::stretchRatio || id == ids::stretchMode || id == ids::followTempo
                || id == ids::sourceTime || id == ids::warpBeat || id == ids::warpBpm
                || tree.hasType (ids::TempoPoint))
            {
                warpBakePending = true;
                lastTempoEditMs = juce::Time::getMillisecondCounter();
            }
            modelChanged();
        }
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child) override
        {
            if (parent.hasType (ids::TempoMap) || child.hasType (ids::TempoPoint)
                || parent.hasType (ids::WarpMarkers) || child.hasType (ids::WarpMarker))
            {
                warpBakePending = true;
                lastTempoEditMs = juce::Time::getMillisecondCounter();
            }
            modelChanged();
        }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int) override
        {
            if (parent.hasType (ids::TempoMap) || child.hasType (ids::TempoPoint)
                || parent.hasType (ids::WarpMarkers) || child.hasType (ids::WarpMarker))
            {
                warpBakePending = true;
                lastTempoEditMs = juce::Time::getMillisecondCounter();
            }
            modelChanged();
        }
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override              { modelChanged(); }
        void valueTreeParentChanged (juce::ValueTree&) override                            { modelChanged(); }

        // UI refresh (playhead, status) + engine garbage collection.
        void timerCallback() override;

        // Recording.
        void toggleRecord();
        void stopRecordingAndPlaceTake();
        void drainRecording();
        void placeMidiTake (const std::vector<juce::int64>& loopBoundaries);

        // ── MIDI input ────────────────────────────────────────────────────────
        // On-screen keyboard (message thread) and controllers (MIDI thread)
        // both funnel through the MidiKeyboardState, so these listener
        // callbacks are the single place live notes get routed + recorded.
        void handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity) override;
        void handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float velocity) override;
        void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
        void pushMidiRecordEvent (const juce::MidiMessage&);
        void drainMidiControlMappings();
        void drainControlSurfaceEvents();
        void executeControlCommand (control_surface::Command);
        void requestMidiLearn (const juce::String& targetType,
                               const juce::String& targetId, int targetParam = -1);

        // Enable every currently-connected MIDI input. Called at startup AND
        // whenever the OS device list changes, so controllers plugged in after
        // launch start working without a restart (hot-plug).
        void refreshMidiInputs();
        void refreshControlSurface();
        void configureControlSurface();
        void sendControlSurfaceFeedback (bool force = false);
        void refreshMidiClockOutput();
        void refreshMidiClockInput();
        void refreshAbletonLink();
        void configureMidiClockSync();
        void publishMidiClockTransport();
        void publishAbletonLinkTransport();
        void drainMidiClockInput();
        void drainAbletonLink();

        // Persist the audio device selection (interface, sample rate, buffer)
        // whenever it changes, so it is restored on the next launch.
        void changeListenerCallback (juce::ChangeBroadcaster*) override;

        int computeLiveTargetTrack() const;   // edited clip's track, else selection
        void showEditor (juce::ValueTree midiClip);
        // Drop a clip belonging to a track the user has since moved away from,
        // so the MIDI editor never edits a track you are not looking at.
        void syncEditorToSelectedTrack();
        void hideEditor();
        void openAudioClipEditor (juce::ValueTree audioClip);   // double-click an audio clip
        void openVocalPitchEditor (juce::ValueTree audioClip);
        void sendClipSlicesToSampler (juce::ValueTree audioClip,
                                      std::vector<double> boundaries);

        // Chop to samples: slice a clip (as it sounds) or an audio file, save
        // the slices as WAV files and fill DrumMachine's pads with them.
        // An audio clip as it sounds in time, from its start (trim, stretch,
        // warp and vocal edits; not gain, fades or envelopes).
        struct RenderedClip
        {
            std::shared_ptr<juce::AudioBuffer<float>> audio;   // null on failure
            double sampleRate = 0.0;
            juce::String error;
        };
        RenderedClip renderClipAsHeard (juce::ValueTree audioClip, const juce::String& loadingMessage);
        void openSliceEditorForClip (juce::ValueTree audioClip);
        void openSliceEditorForFile (const juce::File& file);
        void chopAudioFileInteractive();
        void openSliceEditor (SliceEditor::Source, double midiClipStartSeconds);
        std::vector<SliceEditor::DrumMachineTarget> drumMachineTargets();
        juce::String sendSlicesToDrumMachine (const SliceEditor::SendRequest&, double midiClipStartSeconds);
        std::optional<juce::PluginDescription> enabledBundledPlugin (const juce::String& name);
        // Applies a whole state to a hosted plug-in (undoable host edits).
        std::shared_ptr<PluginStateChange::Applier> pluginStateApplier;
        void saveClipGrooveTemplate (juce::ValueTree audioClip,
                                     std::vector<double> transientTimes,
                                     double stepBeats);

        // ── Shell (view-based layout) ─────────────────────────────────────────
        // The window is one of three top-level views. Arrange is the default a
        // beginner never leaves; Mix and Edit give a full-screen surface. The
        // bottom of Arrange is a dock that tabs between the mixer and the MIDI
        // editor, so they no longer fight over a single slot.
        enum class ShellView { arrange, mix, edit };
        void setView (ShellView);
        void setBottomTab (int tab);          // 0 = mixer, 1 = piano roll/editor, 2 = launcher

        // ── Launcher capture (performance → arrangement) ──────────────────────
        // While armed, the timer logs each launch/stop (times snapped to the bar
        // grid the engine fires on); disarming materializes the log as linked
        // clips in ONE undo step — no audio re-recording, just clip placement.
        void toggleLauncherCapture();
        struct CaptureEvent { int trackIdx; int scene; double start, end; };
        bool launcherCaptureArmed = false;
        std::array<int,    PlaybackEngine::maxTracks> capPrev {};    // playing scene per track
        std::array<double, PlaybackEngine::maxTracks> capStart {};   // when it started (sec)
        std::vector<CaptureEvent> capEvents;
        int capShownCount = -1;   // last event count flashed in the status bar
        void setDockSplit (bool);             // mixer + editor side-by-side
        void toggleDetachedDockPanel (int index);
        void detachDockPanel (int index);
        void redockDockPanel (int index, bool focusPanel = true);
        void redockAllDockPanels();
        void restoreDetachedDockPanels();
        bool isDockPanelDetached (int index) const;
        bool hasDockedPanel() const;
        juce::Component& dockPanelComponent (int index);
        void syncDockPanelControls();
        void showDockPanelsMenu();
        void updateShellVisibility (bool animate = true); // show/hide children for the current view
        void syncInspectorToSelection (bool force = false);
        void selectTrackFromMixer (juce::ValueTree track);
        void focusDevicesForTrack (juce::ValueTree track);
        void focusDevicesForMaster();
        void savePanelSizes();                // persist browser/tray/dock sizes to settings
        void applyThemeChoice (int themeId);  // swap palette/style, persist, repaint
        void lookAndFeelChanged() override;   // re-apply cached colours on theme switch

        // ── Plugin hosting (message thread) ───────────────────────────────────
        // Instances live in this map; snapshots hold shared_ptr copies, so a
        // removed plugin dies only after the audio thread has let go of the
        // last snapshot referencing it.
        void maybeAutoScanPlugins();          // first-run scan so plugins are findable
        void bootstrap();                     // deferred heavy init (audio device + scan) behind the splash
        void syncPluginInstances();           // create/destroy to match model
        void syncNativeStripProcessors();     // permanent EQ/comp/limiter instances
        std::shared_ptr<juce::AudioProcessor> nativeStripProcessor (
            const juce::ValueTree& owner, ProjectModel::NativeModule module) const;
        void capturePluginStates();           // → model blobs (before save)
        std::vector<juce::ValueTree> missingPluginNodes() const;
        bool retryMissingPlugin (const juce::String& nodeId);
        int retryAllMissingPlugins();
        void warnAboutMissingPlugins();
        void scheduleMissingPluginCheck();
        void openModulationDialog (juce::ValueTree track);
        void openHardwareInsertDialog (juce::ValueTree track);
        void openMidiMappings();
        void openPluginEditor (const juce::String& nodeId);
        // The master's built-in EQ, Compressor or Limiter in a plug-in window.
        void openNativeModuleWindow (const juce::ValueTree& owner, ProjectModel::NativeModule module);
        // A device's window by id: a hosted plug-in's node id, or a built-in
        // module's key ("master:eq").
        void openDeviceWindow (const juce::String& id);
        // Wires what every device window shares: keys, state, chips, placing.
        void showDeviceWindow (std::unique_ptr<PluginWindow> window, const juce::String& id);
        // Closes a built-in module's window before its processor is replaced.
        void closeNativeModuleWindow (const juce::String& key);
        void openPluginManager();
        // Channel-strip presets: the track's sound (fader / pan / input stage /
        // plugin chain + state) saved as one file, recallable onto any track.
        static juce::File stripPresetFolder();
        void saveStripPreset (juce::ValueTree track);
        void loadStripPreset (juce::ValueTree track);
        void loadPresetOntoTrack (juce::ValueTree track, const juce::File& presetFile);

        // User actions.
        void loadAudioFileInteractive();
        // `prepared` lets an import hand over audio it already decoded on a
        // background thread. Passing nullptr decodes inline, which is only
        // acceptable for a single file the user is already waiting on (the end
        // of a recording), never for an import.
        juce::ValueTree addClipFromFile (const juce::File&, juce::ValueTree track,
                                         double startSeconds,
                                         std::shared_ptr<const LoadedSample> prepared = nullptr);

        // Decodes off the message thread with progress and cancellation, then
        // adopts the results here inside one undo transaction. `trackIndex < 0`
        // lays each file on a new track; otherwise they go end-to-end on that
        // track. Returns how many clips were placed.
        int importAudioFiles (const juce::StringArray& paths, int trackIndex,
                              double startSeconds, const juce::String& transactionName);

        // Cache hits return immediately. A genuine first load is decoded by the
        // shared import worker behind a cancellable progress window, then adopted
        // on the message thread. This is the only production bridge from a user
        // action that needs a sample immediately to SampleCache::decode().
        std::shared_ptr<const LoadedSample> loadSampleWithProgress (
            const juce::String& sourceId, const juce::File& file,
            const juce::String& title);

        // Decode every audio Source a freshly loaded project references, off the
        // message thread and with progress, so building the engine snapshot
        // afterwards only ever hits the cache. Without this, opening a project
        // decodes every clip inline and the window is frozen for the duration.
        // Returns true when at least one prepared source was adopted.
        bool preloadProjectAudio (const juce::String& title = "Opening project");
        // Save: writes straight to the current project file; only a project
        // that has never been saved asks where to put it.
        // `onCancelled` runs when the user dismisses the location chooser.
        void saveProject (std::function<void()> onSaved = {},
                          std::function<void()> onCancelled = {});
        // Offline renders can't run during a take; tells the user and returns true.
        bool refuseRenderWhileRecording();
        // Save As: always asks for a location (and confirms an overwrite).
        void saveProjectInteractive (std::function<void()> onSaved = {},
                                     std::function<void()> onCancelled = {});
        void saveProjectTo (const juce::File&, std::function<void()> onSaved);
        void openProjectInteractive();
        void chooseProjectFileInteractive();
        // How a mix export someone is waiting on ended (agent export requests).
        struct MixExportOutcome
        {
            juce::String state;          // "done" | "queued" | "cancelled" | "failed"
            juce::String detail;
            juce::File file;
            std::optional<double> truePeakDb;
        };
        using MixExportObserver = std::function<void (const MixExportOutcome&)>;
        // Options sheet -> file chooser -> export/queue. `prefill` replaces the
        // sheet's defaults; `observer` hears how a mix export ended.
        void showExportOptions (bool stems, const ExportParams* prefill = nullptr,
                                MixExportObserver observer = {},
                                const juce::String& title = {});
        void showExportQueue();
        ExportQueueRunSummary runExportQueue();
        void exportMixInteractive (const ExportParams&, bool addToQueue = false,
                                   MixExportObserver observer = {});
        void showHardwareBounceOptions();
        void exportHardwareBounceInteractive (const HardwareBounceParams&,
                                              HardwareReturnOption);
        void exportMidiInteractive();
        void importDawProjectInteractive();
        void exportDawProjectInteractive();
        void exportStemsInteractive (const ExportParams&, bool addToQueue = false);
        void setStemExportTarget (int trackIndex, bool directTap);
        void flattenTrack (juce::ValueTree track);   // persistent reversible Freeze / Unfreeze
        void showAutoSamplerSetup (juce::ValueTree track);
        void autoSampleTrack (juce::ValueTree track, const autosampler::Settings& settings);
        void consolidateSelection();                 // bake a time range of audio clips into one file
        void bounceSelectionInPlace();               // print selected clips/channel to a new audio track
        double computeProjectLengthSeconds() const;
        void openAudioSettings();
        void openSettings();
        void openAbout();
        void openCommandPalette();   // Cmd+K: type-to-run any menu command
        void toggleFullScreen();     // Cmd+Ctrl+F
        void openShortcuts();   // keyboard-shortcut cheat-sheet ('?' / Help menu)
        void openWelcome();   // first-run / New: starter-template chooser
        void startNewProjectFromTemplate (const juce::String& templateId);
        void openGuidedTour();
        // Version, package, OS and audio settings for Help > Report a bug.
        feedback::SystemInfo systemInfoForReports();
        void maybeOpenFirstRunTour();
        void updateStatusText();

        ProjectModel   model;
        project_media::SessionReferences mediaHistory { model.state };
        SampleCache    samples;
        PlaybackEngine engine;
        ToneEngine     tone;
        AppSettings    settings;
        PluginHost     pluginHost { settings };

        std::vector<ExportQueueTask> exportQueue;
        juce::uint64 nextExportQueueId = 1;

        std::map<juce::String, std::shared_ptr<juce::AudioPluginInstance>> instances;
        std::map<juce::String, NativeProcessorRuntime> nativeStripProcessors;
        struct SandboxRuntime
        {
            std::shared_ptr<plugin_sandbox::Process> process;
            double sampleRate = 0.0;
            int blockSize = 0;
            double readySinceMilliseconds = 0.0;
            bool offline = false;
            std::uint64_t offlineGeneration = 0;
        };
        std::map<juce::String, SandboxRuntime> sandboxRuntimes;
        std::uint64_t offlineSandboxGeneration = 0;
        std::map<juce::String, plugin_sandbox::RecoveryState> sandboxRecovery;
        // Declared after instances so watcher listeners are detached first.
        std::map<juce::String, std::vector<std::unique_ptr<PluginParamWatcher>>>
            pluginParamWatchers;
        std::map<juce::String, std::unique_ptr<PluginStateWatcher>> pluginStateWatchers;
        std::set<juce::String> failedPlugins;   // nodes whose plugin wouldn't load (no retry storm)
        std::map<juce::String, std::unique_ptr<PluginWindow>> pluginWindows;
        // The main window's native id the plug-in windows were made tool
        // windows of; re-applied if the main window's native window changes.
        std::uint64_t pluginWindowOwnerId = 0;
        // Where an in-app sample drag becomes a system drag (PluginEditorDrops.h).
        bool isOverPluginEditor (juce::Point<int> screenPosition) const;

        // In-app floating windows (settings / about / FX chain / …) — overlay the
        // app instead of native OS dialogs. showFloating adds + centres one and
        // owns the content; closeFloating retires it.
        std::vector<std::unique_ptr<FloatingWindow>> floatingWindows;
        FloatingWindow* showFloating (const juce::String& title,
                                      std::unique_ptr<juce::Component> content);

        // Animated boot splash overlay (created in the ctor, removed on finish).
        std::unique_ptr<SplashScreen> splash;
        std::unique_ptr<GuidedTourOverlay> guidedTour;

        // Auto-punch: record only inside the loop region (cached here from
        // onLoopChanged so toggling punch can re-send the region to the engine).
        bool   punchEnabled  = false;
        int    midiRecordMode = 0;       // 0 new take, 1 overdub, 2 replace
        int audioRecordMode = 0;   // 0 take (stash + comp), 1 layer, 2 replace
        bool   loopOnCache   = false;
        double loopStartCache = 0.0, loopEndCache = 0.0;
        void closeFloating (FloatingWindow*);
        double hostSampleRate = 44100.0;
        realtime::DeviceThreadKeeper audioThreadKeeper;   // Linux: keeps the device thread realtime
        int    hostBlockSize  = 512;
        std::atomic<int> monitorOutputOffset { 0 };
        std::atomic<int> cueOutputOffset { -1 };
        std::atomic<double> linkProjectBpm { 120.0 };
        std::atomic<double> linkQuantum { 4.0 };

        juce::MidiKeyboardState keyboardState;
        MidiClockOutput midiClockOutput;
        ExternalMidiOutput externalMidiOutput;
        AbletonLinkSync abletonLink;
        enum class MidiSyncEventType : uint8_t
        {
            clock, start, continuePlaying, stop, songPosition,
            mmcPlay, mmcStop, mmcPause, mmcRecordStart, mmcRecordStop,
            mmcFastForward, mmcRewind, mmcLocate, mtcQuarterFrame, mtcFullFrame
        };
        struct MidiSyncEvent
        {
            MidiSyncEventType type = MidiSyncEventType::clock;
            double timestampMs = 0.0;
            int value = 0;
            int aux = 0;
            juce::int64 deviceHash = 0;
        };
        static constexpr int midiSyncFifoSize = 512;
        juce::AbstractFifo midiSyncFifo { midiSyncFifoSize };
        std::array<MidiSyncEvent, midiSyncFifoSize> midiSyncEvents {};
        std::atomic<juce::int64> midiClockInputDeviceHash { 0 };
        std::atomic<bool> midiSyncOverflowed { false };

        struct MidiControlEvent
        {
            uint8_t kind = 0;       // 0 CC, 1 pitch bend, 2 channel pressure, 3 poly pressure, 4 note gate
            uint8_t number = 0;     // CC or note number
            uint8_t channel = 1;
            float value = 0.0f;
            juce::int64 deviceHash = 0;
        };
        static constexpr int midiControlFifoSize = 512;
        juce::AbstractFifo midiControlFifo { midiControlFifoSize };
        std::array<MidiControlEvent, midiControlFifoSize> midiControlEvents {};
        std::atomic<bool> midiControlOverflowed { false };
        std::atomic<bool> midiLearnArmed { false };
        juce::String midiLearnTargetType, midiLearnTargetId; // message thread only
        int midiLearnTargetParam = -1;
        std::map<juce::String, bool> midiCommandPressed;

        static constexpr int controlSurfaceFifoSize = 512;
        juce::AbstractFifo controlSurfaceFifo { controlSurfaceFifoSize };
        std::array<control_surface::Event, controlSurfaceFifoSize> controlSurfaceEvents {};
        control_surface::Decoder controlSurfaceDecoder; // MIDI callback thread only
        std::atomic<int> controlSurfaceProtocol { 0 };
        std::atomic<juce::int64> controlSurfaceInputHash { 0 };
        std::atomic<bool> controlSurfaceOverflowed { false };
        std::unique_ptr<juce::MidiOutput> controlSurfaceOutput;
        int controlSurfaceBank = 0;
        int controlSurfaceShuttleDirection = 0;
        double controlSurfaceShuttleTimestampMs = 0.0;
        double lastControlSurfaceEditMs = -1000.0;
        double lastControlSurfacePingMs = -1000.0;
        std::array<int, 8> controlSurfaceFaderFeedback {};
        std::array<int, 8> controlSurfacePanFeedback {};
        std::array<int, 8> controlSurfaceButtonFeedback {};
        int controlSurfaceMasterFaderFeedback = -1;
        int controlSurfaceTransportFeedback = -1;
        std::map<juce::String, int> lastTouchedPluginParam;
        midi_sync::ClockFollower midiClockFollower;
        midi_sync::MtcQuarterFrameDecoder mtcDecoder;
        int pendingMidiSongPosition = -1;
        bool externalClockTransportRunning = false;
        juce::int64 externalClockPulses = 0;
        double externalClockBaseQuarter = 0.0;
        double externalClockRunStartedMs = 0.0;
        int mmcShuttleDirection = 0;
        double lastMmcShuttleMs = 0.0;
        bool externalMtcRunning = false;
        bool externalMachineTransportRunning = false;
        double lastMtcMessageMs = 0.0;
        double lastExternalTempoApplyMs = 0.0;
        double lastExternalTempoBpm = 0.0;
        std::uint64_t lastLinkTransportGeneration = 0;
        double lastLinkTempoApplyMs = 0.0;
        double lastLinkTempoBpm = 0.0;
        std::size_t lastLinkPeerCount = 0;
        // Fires when the OS MIDI device list changes (hot-plug); declared here so
        // it is destroyed with the component. Assigned in the constructor.
        juce::MidiDeviceListConnection midiDeviceConnection;

        TransportBar transportBar;
        TimelineView timeline { model };
        TimelineToolbar timelineToolbar { timeline.snapControl(), timeline.followControl() };
        SelectionActionBar selectionBar;       // actions for the selected clip or time range
        // First run: the starting points, as cards over the empty timeline.
        std::unique_ptr<StartCards> startCards;
        bool startCardsLeaving = false;
        void showStartCards();
        void dismissStartCards (bool thenTour);
        void positionStartCards (const ShellLayout::Result&);
        juce::String selectionBarShowing;      // what it was last told, so it only updates on change
        MixerView    mixer    { model };
        BrowserPanel browser  { settings, samples.getWildcardPatterns() };
        LauncherPanel launcher { model };   // the playable clip grid (dock tab)
        EditorPanel  editor   { model, keyboardState };
        std::array<std::unique_ptr<DetachedDockWindow>, 3> detachedDockWindows;
        TrackInspector inspector { model, pluginHost, settings }; // selected track's Devices context
        // The message and the widget that shows it are separate: the message
        // is posted and read back all over MainComponent, while where it
        // appears is a layout decision (see ui/StatusLine.h).
        StatusLine   statusLabel;
        ToastOverlay toast;

        // ── Agent access (opt-in; docs/AGENT_ACCESS.md) ───────────────────────
        // Local MCP agents reach the project through the dishsoap-mcp helper
        // and a per-user socket. The bridge exists for the component's whole
        // life; its socket only while Settings > General > Agent access is on.
        // The shell-bar indicator is visible whenever agents may connect and
        // highlighted while one is connected.
        class AgentBridge;
        std::unique_ptr<AgentBridge> agentBridge;
        void applyAgentAccessSetting();
        void refreshAgentIndicator();
        void showAgentIndicatorMenu();

        // Renders any component's setTooltip() text on hover. Parentless so it
        // lives as its own desktop window floating above every panel (giving it
        // `this` would bury it under the panels added later in the ctor). Without
        // an instance alive, tooltips never show — this lights them all up.
        juce::TooltipWindow tooltipWindow { nullptr, 600 };

        // Shell chrome + state.
        ShellRail        rail;   // menu, workspaces, Sounds / Devices, Keys
        SegmentedControl dockTabs   { { "Mixer", "MIDI editor", "Dumpster" } };
        ShellTextButton  dockSplitButton { "Split" };   // show both dock panels at once
        ShellTextButton  dockPanelsButton { "Panels" };  // detach/re-dock Mixer, MIDI editor, Dumpster
        ShellTextButton  dockCollapseButton;             // fold the dock down to its bar, or open it again
        bool dockPanelsRestored = false;

        // QWERTY musical keyboard: while engaged, letter keys play the active
        // MIDI track (Z/X shift octave) and app shortcuts are suppressed.
        bool qwertyMode = false;
        ComputerKeyboardPlayer qwertyPlayer { keyboardState };
        // A click on Dish Soap's own controls takes the keyboard back from a
        // plug-in editor that took it, so shortcuts reach the app again.
        desktop_windows::KeyboardReclaimer keyboardReclaimer;
        void setQwertyMode (bool on);
        // Plays the keys held now. The player polls on its own timer; key
        // events from any of the app's windows (plug-in windows included)
        // call this too, so notes start without waiting for the timer.
        void pollQwertyKeys();
        void panic();            // MIDI panic: silence all stuck notes everywhere
        ShellView currentView = ShellView::arrange;
        int       bottomTab    = 0;       // 0 = mixer, 1 = editor, 2 = launcher

        // Draggable dividers + the live panel sizes they edit. Double-click a
        // side divider to collapse/restore that panel (prev size remembered).
        DragHandle browserResizer { DragHandle::Axis::horizontal };
        DragHandle dockResizer    { DragHandle::Axis::vertical };
        DragHandle dockSplitResizer { DragHandle::Axis::horizontal };   // mixer|editor divider
        int browserW = theme::metrics::sidePanel, dockH = 296;
        int browserWPrev = theme::metrics::sidePanel;

        // Distraction-free: everything except the transport, the arrangement and
        // the status line goes away. Full screen (Cmd+Ctrl+F) hides the WINDOW's
        // chrome; this hides the APP's, which is the one that was actually in
        // the way. It remembers what it collapsed so the toggle restores your
        // layout rather than a default one.
        bool distractionFree = false;
        int  dfBrowserW = theme::metrics::sidePanel;
        bool dfInspectorOpen = false;
        void toggleDistractionFree();

        // The left column shows one explicit context in Arrange and Mix: Sounds
        // or the selected track's Devices. browserW is their shared width;
        // `lastInspectId` debounces the per-frame selection poll.
        bool inspectorOpen = false;
        int  inspectorW    = 240;   // fallback for legacy Devices-open/browser-collapsed layouts
        juce::String lastInspectId;
        bool inspectingMaster = false;
        juce::String masterAnchorTrackId;
        // The shell's geometry for the window as it is now (see ui/ShellLayout.h).
        ShellLayout::Result shellLayout() const;
        juce::Rectangle<int> floatingArea() const;   // where floating panels and plug-in windows stay
        void syncRail();                             // tell the rail what is showing
        void toggleSidePanel (int which);            // 0 Sounds, 1 Devices: open it, or close it if showing
        void positionToast (const ShellLayout::Result&);
        void refreshSelectionBar();                  // show, update or hide it for the current selection
        void setDockCollapsed (bool);                // fold the dock to its bar, or open it
        void saveDockState();                        // tab, split and collapsed, for next time
        void refreshDockCollapseButton();            // its arrow and name follow the state
        void positionSelectionBar (const ShellLayout::Result&);
        void keepSidePanelAboveWorkspace();          // so it can slide over the timeline on a narrow window

        // Advanced-mode dock split: mixer (left) + editor (right) at once.
        bool dockSplit    = false;
        bool dockCollapsed = false;   // only the dock's bar shows
        int  dockMixerW   = -1;   // px of the mixer pane in split; -1 = half on first layout
        int  lastDockBodyW = 0;   // dock body width cached in resized(), for drag clamping

        std::unique_ptr<juce::FileChooser> chooser;   // kept alive across async dialogs
        // Native choosers (kdialog, zenity...) are not modal to JUCE, so the
        // open one is tracked here; agent edits wait until it closes.
        void launchChooser (int chooserFlags, std::function<void (const juce::FileChooser&)> callback);
        const juce::FileChooser* openChooser = nullptr;
        juce::File projectFile;                       // last saved/opened location

        struct ActiveAudioTake
        {
            ActiveAudioTake (juce::String id, int first, int channels, int bufferSamples,
                             int internalSlot = -1)
                : trackId (std::move (id)), firstChannel (first), numChannels (channels),
                  resampleSlot (internalSlot), routedBuffer (channels, bufferSamples) {}

            juce::String trackId;       // snapshotted at record-start; arm changes do not retarget a take
            int firstChannel = 0;
            int numChannels  = 2;
            int resampleSlot = -1;    // -1 = hardware; otherwise stereo internal-capture lane
            juce::String resampleSourceId;  // "master" or persistent bus/return track id
            TakeRecorder recorder;
            juce::AudioBuffer<float> routedBuffer;
        };
        std::vector<std::unique_ptr<ActiveAudioTake>> audioTakeTargets;
        juce::AudioBuffer<float> drainBuffer {
            PlaybackEngine::maxRecordInputChannels, 16384 };   // FIFO → per-track disk shuttles
        juce::AudioBuffer<float> resampleDrainBuffer {
            PlaybackEngine::maxResampleTargets * 2, 16384 };

        // While exporting, the audio callback outputs silence so the offline
        // renderer has the engine to itself (no realtime/offline race).
        std::atomic<bool> exporting { false };
        // Stem export: when >= 0, the snapshot makes only this source track
        // audible. -1 = normal (full mix).
        int exportSoloTrack = -1;
        int exportDirectTapTrack = -1;
        bool exportTapPreFader = false;
        // Consolidate: when >= 0, this track renders DRY - no inserts, no
        // fader/pan/trim, no sends. Consolidating is meant to bake the CLIPS
        // (their gain, fades and stretch), not the mix; baking the channel in
        // too would apply it twice the moment you played the result back.
        int exportDryTrack = -1;
        int exportClipFilterTrack = -1;
        std::set<juce::String> exportClipIds;

        // Live MIDI recording: producers may be on the MIDI thread, so events
        // cross to the message thread through a lock-free ring, then collect
        // in midiTakeEvents until the take ends.
        struct MidiRecEvent
        {
            double time;
            juce::MidiMessage msg;
            juce::int64 captureSample = 0;  // monotonic within a take; timeline time may loop
        };
        juce::AbstractFifo midiRecFifo { 1024 };
        std::array<MidiRecEvent, 1024> midiRecRing {};
        juce::SpinLock midiRecordWriterLock;

        // Retrospective capture: note on/offs are ALWAYS pushed here (wall
        // clock, since the playhead is frozen while stopped), drained by the UI
        // timer into a rolling 60-second window. "Capture MIDI" turns that
        // window into a clip after the fact.
        juce::AbstractFifo retroFifo { 1024 };
        std::array<MidiRecEvent, 1024> retroRing {};
        std::deque<MidiRecEvent> retroBuffer;
        static constexpr double retroWindowSeconds = 60.0;
        void captureRetrospective();
        void pushRetroEvent (const juce::MidiMessage&);
        int drainRetrospectiveEvents();
        juce::SpinLock retroWriterLock;
        std::atomic<bool> retroOverflowed { false };
        std::vector<MidiRecEvent> midiTakeEvents;
        std::atomic<bool> midiRecording { false };
        std::atomic<bool> midiRecordOverflowed { false };
        std::atomic<int> midiRecordWriters { 0 };
        bool startupAudioWarningShown = false;
        bool startupAudioOutputOnly = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
    };
}
