#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "RealtimeStateExchange.h"
#include "SimpleSynth.h"
#include "HeldNoteTracker.h"
#include "../io/SampleCache.h"
#include "../hosting/PluginRenderProxy.h"
#include "../model/Automation.h"
#include "../model/LauncherFollowActions.h"
#include "../model/MusicMath.h"
#include "dsp/Biquad.h"   // shared: K-weighting for the LUFS meter
#include "dsp/TrackModulation.h"
#include "dsp/PanLaw.h"   // shared: pan-law curves

namespace dishsoap
{
    // Everything the audio thread needs to play one clip. Plain data, built on
    // the message thread from the model + SampleCache, then frozen.
    struct ClipVoice
    {
        std::shared_ptr<const LoadedSample> sample;   // keeps the audio alive
        double startSeconds   = 0.0;    // position on the timeline
        double lengthSeconds  = 0.0;
        double offsetSeconds  = 0.0;    // where in the Source the clip begins
        double fadeInSeconds  = 0.0;    // fade envelope at each end
        double fadeOutSeconds = 0.0;
        int    fadeCurve      = 1;      // dsp::FadeCurve (0=linear,1=equal-power,2=S)
        float  gain           = 1.0f;
        // Clip-owned envelopes use LOCAL clip seconds. Gain values are
        // absolute dB (replacing the static clip trim while present); pan is a
        // stereo balance from -1..+1. Hidden pre/post-trim points remain in
        // these vectors so extending a clip reveals the original curve.
        std::vector<automation::Point> gainAuto;
        std::vector<automation::Point> panAuto;
        double speed          = 1.0;    // source-consumption rate (tempo follow):
                                        // 1.0 = natural; >1 plays faster+higher (repitch)
        double loopSeconds    = 0.0;    // >0: repeat this much content for the clip's
                                        // whole length instead of going silent past it
    };

    // What the sound browser is auditioning (one voice, plays once through).
    struct PreviewState
    {
        std::shared_ptr<const LoadedSample> sample;   // nullptr = stop
        // Playback speed multiplier for tempo-synced auditioning. 1 = the
        // file's own rate. This REPITCHES (varispeed) rather than stretching:
        // for a two-second decision about whether a loop fits, a tape-speed
        // change is honest and costs nothing, where a stretcher would add
        // latency and artefacts to the very thing you are judging.
        double speed = 1.0;
    };

    // One scheduled note, in TIMELINE seconds (clip window already applied on
    // the message thread). Sorted by startSeconds so the audio thread can scan
    // a block window quickly.
    struct NoteEvent
    {
        struct Expression
        {
            double position = 0.0;  // 0..1 through this rendered note
            int dimension = 0;      // 0=pitch, 1=pressure, 2=timbre
            float value = 0.0f;
        };
        double startSeconds  = 0.0;
        double lengthSeconds = 0.0;
        int    note          = 60;
        float  velocity      = 1.0f;
        int    channel       = 1;   // 1..16; what a multi-timbral plugin splits on
        double probability   = 1.0; // launcher resolves this once per loop pass
        music::NoteCondition condition = music::NoteCondition::always;
        int    conditionCycle = 2;
        int    sourceIndex    = 0;   // stable deterministic probability identity
        int    conditionGroup = -1;  // ratchets from one authored note share one gate
        int    conditionPassOffset = 0; // internal content-loop pass within a launcher cycle
        std::vector<Expression> expressions;
    };

    // A MIDI controller event (CC / pitch-bend / aftertouch) flattened onto the
    // timeline. The message is pre-built at native range; the engine only has to
    // stamp its sample offset within the block.
    struct CcEvent
    {
        double           timeSeconds = 0.0;
        juce::MidiMessage msg;
    };

    // Automation for one plugin parameter (normalized 0..1 values).
    struct PluginParamAuto
    {
        int paramIndex = 0;
        float baseValue = 0.0f;
        std::vector<automation::Point> points;
        std::vector<automation::Point> trimPoints;
    };

    // Staged hosting position. The snapshot is ordered midifx → instrument →
    // audiofx, and the engine routes the MidiBuffer through that chain: MIDI-FX
    // transform it in place, the instrument consumes it, audio-FX get none.
    enum class PluginStage { midifx, instrument, audiofx };

    struct PluginOutputRoute
    {
        int destIndex = -1;       // mixer track receiving this auxiliary bus
        int firstChannel = 0;     // flattened JUCE process-buffer channel offset
        int numChannels = 0;      // mono or stereo
        int bufferChannel = -1;   // private per-track auxiliary-storage offset

        int storageChannel() const noexcept
        {
            return bufferChannel >= 0 ? bufferChannel : firstChannel;
        }
    };

    // One hosted plugin in a track's insert chain. The shared_ptr keeps the
    // instance alive for as long as ANY snapshot references it — when the last
    // retired snapshot is freed (message thread), the instance dies there too,
    // never on the audio thread.
    struct PluginSlot
    {
        // AudioProcessor is the render-time contract. MainComponent still owns
        // AudioPluginInstances, while tests can use a tiny deterministic
        // processor without pretending to be a plugin format instance.
        std::shared_ptr<juce::AudioProcessor> instance;
        // When present, rendering/automation use this worker-backed proxy.
        // `instance` remains the control/editor metadata owner until the later
        // remote-editor/state-capture milestone removes in-process ownership.
        std::shared_ptr<PluginRenderProxy> renderProxy;
        PluginStage stage = PluginStage::audiofx;
        bool bypassed    = false;
        int sidechainSourceIndex = -1;   // post-fader key source, rendered first
        int sidechainChannels = 0;       // 1 or 2; 0 = internal detector
        int pluginBufferChannels = 2;    // max(total inputs, total outputs), capped by host scratch
        std::vector<PluginOutputRoute> outputRoutes;
        std::vector<PluginParamAuto> paramAutos;

        bool isValid() const noexcept { return renderProxy != nullptr || instance != nullptr; }
        int getLatencySamples() const noexcept
        {
            return renderProxy != nullptr ? renderProxy->getLatencySamples()
                                          : (instance != nullptr ? instance->getLatencySamples() : 0);
        }
        int getParameterCount() const noexcept
        {
            return renderProxy != nullptr ? renderProxy->getParameterCount()
                : (instance != nullptr ? instance->getParameters().size() : 0);
        }
        bool setParameterValue (int index, float value) const noexcept
        {
            if (renderProxy != nullptr)
                return renderProxy->setParameterValue (index, value);
            if (instance == nullptr) return false;
            const auto& parameters = instance->getParameters();
            if (index < 0 || index >= parameters.size()) return false;
            auto* parameter = parameters[index];
            const float normalised = juce::jlimit (0.0f, 1.0f, value);
            // A hosted plug-in instance hands setValue to the plug-in through
            // its format. A bare in-process processor (the master strip's
            // native EQ, compressor and limiter) has no format wrapper, and its
            // AudioProcessorValueTreeState only refreshes the values its DSP
            // reads when the parameter notifies its listeners: plain setValue
            // moved the knob but not the sound. So do what JUCE's VST3 wrapper
            // does in process() for every bundled plug-in (and the sandbox
            // worker for isolated ones): notify, but only on a real change, so
            // a steady lane costs nothing per block. The listeners attached
            // here (APVTS, the app's watchers, editor attachments) are safe to
            // call from the audio thread.
            if (dynamic_cast<juce::AudioPluginInstance*> (instance.get()) == nullptr)
            {
                if (! juce::approximatelyEqual (parameter->getValue(), normalised))
                    parameter->setValueNotifyingHost (normalised);
                return true;
            }
            parameter->setValue (normalised);
            return true;
        }
        bool acceptsMidi() const noexcept
        {
            return renderProxy != nullptr ? renderProxy->acceptsMidi()
                                          : (instance != nullptr && instance->acceptsMidi());
        }
        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi,
                           const juce::AudioPlayHead::PositionInfo& position,
                           bool offline = false,
                           std::uint64_t offlinePassSerial = 0) const noexcept
        {
            if (renderProxy != nullptr)
            {
                if (offline && ! renderProxy->prepareOfflinePass (offlinePassSerial))
                    return false;
                return renderProxy->processBlock (audio, midi, position);
            }
            if (instance == nullptr)
                return false;
            // The message thread re-prepares processors (sample-rate or buffer
            // change, sidechain or output-bus layout) while this snapshot is
            // live; it suspends them first (suspendProcessing takes this lock).
            // Never wait here: skip the block with silence, as JUCE's own
            // AudioProcessorPlayer does. MIDI is left untouched so a MIDI
            // effect passes notes through and no note-off is lost.
            const juce::ScopedTryLock callbackLock (instance->getCallbackLock());
            if (! callbackLock.isLocked() || instance->isSuspended())
            {
                if (! instance->isMidiEffect())
                    audio.clear();
                return true;
            }
            instance->processBlock (audio, midi);
            return true;
        }
    };

    // A send tap: copy this track's signal into another track's buffer.
    // Sends that are switched off are simply omitted from the snapshot.
    struct SendTap
    {
        int   destIndex = -1;     // engine index of the receiving track
        float levelDb   = -6.0f;
        bool  preFader  = false;  // tap before (true) or after (false) gain+pan
        // Where this send lands in the return's stereo field, -1..+1. A send is
        // a stereo TAP, not a mono source being placed, so centre must be
        // UNITY: the constant-power law is already applied by the track's own
        // pan, and applying it again here cost every centred send 3 dB.
        // Balance instead - attenuate the side you pan away from, nothing else.
        float pan       = 0.0f;
        static void balanceGains (float pan, float& l, float& r) noexcept
        {
            l = pan <= 0.0f ? 1.0f : 1.0f - pan;
            r = pan >= 0.0f ? 1.0f : 1.0f + pan;
        }
        // Send level automation, evaluated per block like the track's own.
        // Automated throws are half of what sends are FOR.
        std::vector<automation::Point> levelAuto;
    };

    // A modulation route: one source → one destination parameter. Built on the
    // message thread (paramRefs resolved to indices, plugin base values
    // captured), applied per block on the audio thread — same discipline as
    // automation. `depth` is normalized; the engine scales it per destination.
    struct ModRoute
    {
        enum class Dest : int { trackGain, trackPan, pluginParam };
        Dest  dest        = Dest::trackGain;
        int   pluginIndex = -1;    // index into TrackVoice::plugins (pluginParam only)
        int   paramIndex  = -1;
        float depth       = 0.0f;  // -1..+1
        float baseValue   = 0.0f;  // pluginParam: captured static value (0..1)
        dsp::ModResponseCurve curve = dsp::ModResponseCurve::linear;
    };

    // One modulation source plus its routes. Transport sources are pure
    // functions of song position; followers use one fixed runtime slot per
    // track and are evaluated once per block from the pre-insert signal.
    struct Modulator
    {
        dsp::TrackModSource source = dsp::TrackModSource::lfo;
        dsp::LfoShape shape = dsp::LfoShape::sine;
        bool   sync      = true;
        double rateHz    = 1.0;
        double rateBeats = 4.0;
        double phase     = 0.0;
        bool   bipolar   = true;
        float attackMs   = 30.0f;
        float releaseMs  = 250.0f;
        float sensitivityDb = 0.0f;
        float macroValue = 0.5f;
        std::array<float, 8> stepValues { 0.0f, 0.75f, 0.25f, 1.0f,
                                                0.5f, 0.85f, 0.35f, 0.65f };
        std::vector<ModRoute> routes;
    };

    // Real-time sink for per-track external hardware MIDI output. Implemented
    // by ExternalMidiOutput (and test spies) without coupling PlaybackEngine
    // to juce_audio_devices.
    struct ExternalMidiSink
    {
        virtual ~ExternalMidiSink() = default;
        virtual bool pushMessage (int portSlot, int forceChannel,
                                  const juce::MidiMessage& message,
                                  double targetTimeMs) noexcept = 0;
    };

    // Per-track external hardware audio insert routing (resolved to compact
    // active device channel offsets on the message thread).
    struct HardwareInsertData
    {
        bool  enabled        = false;
        int   outChannel     = -1;    // compact active device output channel
        int   inChannel      = -1;    // compact active device input channel
        int   numChannels    = 2;     // 1 = mono, 2 = stereo
        float sendGain       = 1.0f;  // linear gain
        float returnGain     = 1.0f;  // linear gain
        float mix            = 1.0f;  // 0 = dry, 1 = wet
        int   latencySamples = 0;     // round-trip compensation latency
    };

    // One track's slice of the snapshot. Mute/solo are already resolved into
    // `audible`, and routing into indices, on the message thread — the audio
    // thread executes the graph, it doesn't interpret the model.
    struct TrackVoice
    {
        std::vector<ClipVoice>  clips;         // audio tracks
        std::vector<NoteEvent>  notes;         // midi tracks (flattened, sorted)
        std::vector<CcEvent>    ccEvents;      // midi controllers (flattened, sorted by time)
        std::vector<juce::MidiMessage> mpeSetup; // zone RPNs, sent once per instrument/config
        std::vector<juce::MidiMessage> mpeClear; // both-zone clear when MPE is disabled
        uint32_t mpeConfig = 0;                // zero = ordinary MIDI
        int mpePitchRange = 48;
        std::vector<SendTap>    sends;
        std::vector<PluginSlot> plugins;       // insert chain, in order
        int   outputIndex = -1;                // track index it feeds; -1 = master
        int   pdcDelaySamples = 0;             // compensation before output
        juce::int64 timingIdentity = 0;         // stable track id hash; protects delay-ring reuse
        int   captureLatencySamples = 0;        // post-fader tap position relative to timeline
        float gainDb  = 0.0f;
        float pan     = 0.0f;                  // -1..+1
        float panLeft = -1.0f;                 // dual-pan input positions
        float panRight = 1.0f;
        // false = balance (turn one side down), true = true stereo pan (move
        // the image). See ProjectModel::setTrackPanMode for the reasoning.
        bool  stereoPan = false;
        bool  dualPan = false;
        // Index of the VCA track scaling this one's fader, or -1. A VCA is not
        // in the render order (it carries no audio); the engine just reads its
        // gain - automation included - and adds it here.
        int   vcaIndex = -1;
        bool  isVca    = false;
        // Mute automation: >= 0.5 means muted at that point. A curve is the
        // wrong shape for a switch, so the engine reads it as a threshold and
        // the gain smoother does the de-clicking it already did.
        std::vector<automation::Point> muteAuto;

        // Pre-fade listen. Solo as it exists here is AFL by construction -
        // muting everything else leaves the soloed track at its fader. PFL is
        // the other question: "what is arriving, before I balanced it", which
        // is what you want when checking a mic that is currently faded down.
        bool  pfl = false;

        // Input stage, applied to the track's own content BEFORE its insert
        // chain — so trim drives the plugins, and a polarity flip fixes a
        // mis-wired mic before anything else reacts to it.
        float trimDb    = 0.0f;
        bool  invertPol = false;
        float hpHz      = 0.0f;   // input high-pass cutoff; 0 = off
        bool  audible = true;
        bool  isMidi  = false;
        int   externalMidiPort = -1;       // ExternalMidiSink port slot; -1 = none
        int   externalMidiChannel = 0;     // 0 = original channel, 1..16 = force channel
        HardwareInsertData hwInsert;

        // Sorted breakpoints; empty = parameter rides the static value above.
        std::vector<automation::Point> gainAuto;
        std::vector<automation::Point> panAuto;
        std::vector<automation::Point> panLeftAuto;
        std::vector<automation::Point> panRightAuto;
        std::vector<automation::Point> gainTrimAuto;
        std::vector<automation::Point> panTrimAuto;
        std::vector<automation::Point> panLeftTrimAuto;
        std::vector<automation::Point> panRightTrimAuto;

        // LFOs routed to this track's params (the mod matrix). Applied on top
        // of automation each block.
        std::vector<Modulator> modulators;
    };

    // An immutable snapshot of "what should be playing" — the engine-side
    // mirror of the model, rebuilt whenever the model changes.
    struct EngineState
    {
        std::vector<TrackVoice> tracks;
        std::vector<int> renderOrder;   // topologically sorted track indices
        std::vector<std::vector<int>> renderLevels; // independent nodes per level
        std::vector<PluginSlot> masterPlugins;   // insert chain on the master sum
        // Master fader automation lives on the Master model node. Empty base
        // means the static atomic value; Trim is an additive dB layer.
        std::vector<automation::Point> masterGainAuto;
        std::vector<automation::Point> masterGainTrimAuto;
        int masterOutputLatencySamples = 0;
        // Active record-time internal taps, slot ordered. -1 = master, -2 =
        // missing source (silence), otherwise a track index in THIS snapshot.
        std::vector<int> resampleSourceIndices;
        music::TempoMap tempoMap;
        music::TimeSignatureMap timeSignatureMap;
        bool fillMode = false;
        bool vocalRendersReady = true;
    };

    // ── Clip launcher snapshot ────────────────────────────────────────────────
    // One playable grid cell, pre-resolved on the message thread (sample loaded,
    // MIDI flattened relative to the slot start). The audio thread keeps only
    // per-track play state (which scene, loop position); launches/stops arrive
    // through lock-free request slots and fire on the next bar boundary.
    struct LauncherSlotVoice
    {
        std::shared_ptr<const LoadedSample> sample;   // audio slots (nullptr for MIDI)
        std::vector<NoteEvent> notes;                 // MIDI slots — times relative to slot start
        std::vector<CcEvent> ccEvents;                // MPE expression, also slot-relative
        double loopSeconds   = 0.0;                   // loop length (the slot clip's length)
        double offsetSeconds = 0.0;                   // content offset into the Source
        float  gain  = 1.0f;
        int    scene = 0;
        int    conditionPassesPerLoop = 1;
        LauncherFollowAction followAction = LauncherFollowAction::none;
        int    followLoops = 1;
        float  followChance = 1.0f;
        int    followTarget = -1;
    };

    struct LauncherState
    {
        std::vector<std::vector<LauncherSlotVoice>> tracks;   // [trackIndex] → its slots
    };

    // Phase 3 playback engine: a routed graph.
    //
    //   per track (in render order):
    //     clips + anything routed/sent here
    //       → [pre-fader send taps]
    //       → [automated gain × constant-power pan] → peak meter
    //       → [post-fader send taps]
    //       → its output (another track's buffer, or the master sum)
    //   master:  Σ → [master gain] → out
    //
    // All buffers are pre-allocated and the snapshot carries both a stable
    // topological order and independent dependency levels. Nodes within a level
    // may render concurrently; their sends/routes are reduced serially in the
    // stable order, and per-edge compensation is applied before main routing.
    //
    // Threading contract: prepare()/process() on the audio thread; everything
    // else message-thread, crossing via atomics + RealtimeStateExchange.
    class PlaybackEngine
    {
    public:
        PlaybackEngine();
        ~PlaybackEngine();

        static constexpr int maxTracks = 64;       // buffers/smoothers/meters pre-allocated
        static constexpr int maxRecordInputChannels = 16;
        static constexpr int maxHardwareChannels = 32;
        static constexpr int maxResampleTargets = 8;
        static constexpr int maxPluginBusChannels = 32; // main + 15 stereo auxiliaries

        struct HardwarePingResult
        {
            enum class State { idle, running, complete, failed };
            State state = State::idle;
            int latencySamples = 0;
            float peakLevel = 0.0f;
        };

        struct MonitorInputRoute
        {
            int firstChannel = 0;
            int numChannels  = 2;
            int destTrackIndex = -1;
        };

        // Input high-pass state: two biquads per track (one per channel),
        // pre-allocated like every other per-track resource. `inputHpHz` caches
        // the cutoff the coefficients were built for, so the audio thread only
        // recomputes them when the setting actually changed - never per sample,
        // and never allocating.
        std::array<std::array<dsp::Biquad, 2>, maxTracks> inputHp {};
        std::array<float, maxTracks> inputHpHz {};
        static constexpr int maxPdcSamples = 65536; // compensation ring capacity

        // ── Audio thread ──────────────────────────────────────────────────────
        void setPreFaderMetering (bool pre) noexcept { preFaderMetersA.store (pre, std::memory_order_relaxed); }
        bool isPreFaderMetering() const noexcept     { return preFaderMetersA.load (std::memory_order_relaxed); }

        float getMasterCorrelation() const noexcept { return masterCorrelation.load (std::memory_order_relaxed); }

        // Highest inter-sample peak since the last clear (linear gain).
        float getMasterTruePeak() const noexcept { return masterTruePeak.load (std::memory_order_relaxed); }
        void  clearMasterTruePeak() noexcept     { masterTruePeak.store (0.0f, std::memory_order_relaxed); }

        // Copy the goniometer ring out for painting. Returns how many pairs
        // were written (always gonioSize once the engine has been running).
        int getGoniometerPoints (float* left, float* right, int maxPoints) const noexcept
        {
            const int n = juce::jmin (maxPoints, gonioSize);
            for (int i = 0; i < n; ++i)
            {
                left[i]  = gonioL[(size_t) i].load (std::memory_order_relaxed);
                right[i] = gonioR[(size_t) i].load (std::memory_order_relaxed);
            }
            return n;
        }

        // Analysis ring for the tuner: a MONO sum of the master output, kept at
        // full rate (unlike the goniometer, which decimates) because a pitch
        // detector needs real samples, and long enough to hold a couple of
        // periods of a low E.
        static constexpr int tunerSize = 8192;
        double getSampleRate() const noexcept { return sampleRate; }
        int getTunerSamples (float* dest, int maxSamples) const noexcept
        {
            const int n = juce::jmin (maxSamples, tunerSize);
            const int w = tunerWrite.load (std::memory_order_relaxed);
            // Copy oldest-first so the caller gets a contiguous stretch of time.
            for (int i = 0; i < n; ++i)
                dest[i] = tunerRing[(size_t) ((w + tunerSize - n + i) % tunerSize)]
                              .load (std::memory_order_relaxed);
            return n;
        }

        // 0..1+ (over 1 = the callback took longer than real time - a dropout).
        float getCpuLoad() const noexcept   { return cpuLoad.load (std::memory_order_relaxed); }
        int  getOverrunCount() const noexcept { return overrunCount.load (std::memory_order_relaxed); }
        void clearOverrunCount() noexcept   { overrunCount.store (0, std::memory_order_relaxed); }
        int  getDiskDropoutCount() const noexcept
        {
            return diskDropoutCount.load (std::memory_order_relaxed);
        }
        int getDiskProtectionLevel() const noexcept
        {
            return diskProtectionLevel.load (std::memory_order_relaxed);
        }
        void clearDiskDropoutCount() noexcept
        {
            diskDropoutCount.store (0, std::memory_order_relaxed);
        }

        void setMonitorMono (bool on) noexcept   { monitorMonoA.store (on, std::memory_order_relaxed); }
        bool getMonitorMono() const noexcept     { return monitorMonoA.load (std::memory_order_relaxed); }
        void setMonitorDim (bool on) noexcept    { monitorDimA.store (on, std::memory_order_relaxed); }
        bool getMonitorDim() const noexcept      { return monitorDimA.load (std::memory_order_relaxed); }
        void setMonitorSolo (int side) noexcept  { monitorSoloA.store (side < 0 ? 0 : side > 2 ? 0 : side, std::memory_order_relaxed); }
        int  getMonitorSolo() const noexcept     { return monitorSoloA.load (std::memory_order_relaxed); }
        void setMonitorReference (bool on, float dB) noexcept
        {
            monitorReferenceDbA.store (juce::jlimit (-60.0f, 0.0f, dB),
                                       std::memory_order_relaxed);
            monitorReferenceA.store (on, std::memory_order_relaxed);
        }
        bool getMonitorReference() const noexcept
        {
            return monitorReferenceA.load (std::memory_order_relaxed);
        }
        float getMonitorReferenceDb() const noexcept
        {
            return monitorReferenceDbA.load (std::memory_order_relaxed);
        }
        float getMonitorOutputGain() const noexcept
        {
            return (monitorDimA.load (std::memory_order_relaxed) ? 0.1f : 1.0f)
                 * (monitorReferenceA.load (std::memory_order_relaxed)
                        ? juce::Decibels::decibelsToGain (
                              monitorReferenceDbA.load (std::memory_order_relaxed))
                        : 1.0f);
        }
        void setCueGainDb (float dB) noexcept
        {
            cueGainDb.store (juce::jlimit (-60.0f, 12.0f, dB), std::memory_order_relaxed);
        }
        float getCueGainDb() const noexcept
        {
            return cueGainDb.load (std::memory_order_relaxed);
        }

        void prepare (double sampleRate, int maxBlockSize);

        // Parallel graph rendering is automatic, but keeping an explicit serial
        // mode makes bit-for-bit regression tests and difficult plugin diagnosis
        // possible without rebuilding the app.
        void setMulticoreRenderingEnabled (bool enabled) noexcept
        {
            multicoreEnabled.store (enabled, std::memory_order_relaxed);
        }
        bool isMulticoreRenderingEnabled() const noexcept
        {
            return multicoreEnabled.load (std::memory_order_relaxed);
        }
        int getRenderWorkerCount() const noexcept
        {
            return renderWorkerCount.load (std::memory_order_acquire);
        }
        // Message thread, every so often: where a scheduler service has put
        // the render workers back to ordinary priority, asks for realtime
        // again. Until it is granted, rendering stays on the device thread.
        void maintainRealtimeWorkers();

        int getLastParallelNodeCount() const noexcept
        {
            return lastParallelNodeCount.load (std::memory_order_relaxed);
        }

        // Call FIRST in the device callback, while the buffer still holds the
        // device INPUT (process() clears it). Feeds the record FIFO and the
        // monitor scratch.
        void captureInput (const juce::AudioBuffer<float>& buffer);

        // With cueOutput, PFL is written there while the main mix remains in
        // buffer. Without it, PFL retains the single-output fallback and
        // replaces buffer. Both buffers must have the same sample count.
        // When deviceOutput is supplied (the full active device output buffer),
        // per-track hardware audio inserts and round-trip Ping pulses write
        // into their non-overlapping physical channels.
        void process (juce::AudioBuffer<float>& buffer,
                      juce::AudioBuffer<float>* cueOutput = nullptr,
                      juce::AudioBuffer<float>* deviceOutput = nullptr,
                      int mainOffset = 0,
                      int cueOffset = -1);

        // Attach or detach the lock-free external hardware MIDI sink (message
        // thread). Must outlive the audio callback or be cleared to nullptr
        // before destruction.
        void setExternalMidiSink (ExternalMidiSink* sink) noexcept
        {
            externalMidiSink.store (sink, std::memory_order_release);
        }

        // Round-trip hardware latency Ping (message thread -> audio thread).
        // Emits a 4-sample bipolar impulse on compactOutChannel and measures
        // the exact sample delay until the return arrives on compactInChannel.
        void startHardwarePing (int compactOutChannel, int compactInChannel) noexcept
        {
            hwPingOutChA.store (compactOutChannel, std::memory_order_relaxed);
            hwPingInChA.store (compactInChannel, std::memory_order_relaxed);
            hwPingLatencyA.store (0, std::memory_order_relaxed);
            hwPingPeakA.store (0.0f, std::memory_order_relaxed);
            hwPingStateA.store ((int) HardwarePingResult::State::running,
                                std::memory_order_release);
            hwPingCancelReq.store (false, std::memory_order_relaxed);
            hwPingStartReq.store (true, std::memory_order_release);
        }

        void cancelHardwarePing() noexcept
        {
            hwPingStartReq.store (false, std::memory_order_relaxed);
            hwPingCancelReq.store (true, std::memory_order_release);
            hwPingStateA.store ((int) HardwarePingResult::State::idle,
                                std::memory_order_release);
        }

        HardwarePingResult getHardwarePingResult() const noexcept
        {
            HardwarePingResult r;
            r.state = static_cast<HardwarePingResult::State> (
                hwPingStateA.load (std::memory_order_acquire));
            r.latencySamples = hwPingLatencyA.load (std::memory_order_relaxed);
            r.peakLevel = hwPingPeakA.load (std::memory_order_relaxed);
            return r;
        }

        // Offline stem export can replace the master sum with one processed
        // track buffer. Atomic because the render thread reads it per block.
        void setExportTrackTap (int trackIndex, bool preFader = false) noexcept
        {
            exportTrackTapPreFader.store (preFader, std::memory_order_relaxed);
            exportTrackTap.store (trackIndex, std::memory_order_relaxed);
        }
        int getLastExportTrackTapLatencySamples() const noexcept
        {
            return exportTrackTapLatency.load (std::memory_order_relaxed);
        }

        // Replace one MIDI track's arrangement with one sample-accurate note
        // without editing the project. The staged MIDI FX -> instrument ->
        // audio FX chain still runs, which is what auto-sampler capture needs.
        // Pass a negative track to clear it. Offline/message thread only.
        void setOfflineMidiProbe (int trackIndex, int note, float velocity,
                                  juce::int64 noteOnSample,
                                  juce::int64 noteOffSample) noexcept
        {
            offlineProbeNote.store (juce::jlimit (0, 127, note), std::memory_order_relaxed);
            offlineProbeVelocity.store (juce::jlimit (1, 127,
                juce::roundToInt (velocity * 127.0f)), std::memory_order_relaxed);
            offlineProbeOnSample.store (juce::jmax<juce::int64> (0, noteOnSample),
                                        std::memory_order_relaxed);
            offlineProbeOffSample.store (juce::jmax (noteOnSample + 1, noteOffSample),
                                         std::memory_order_relaxed);
            offlineProbeTrack.store (trackIndex, std::memory_order_release);
        }
        void clearOfflineMidiProbe() noexcept
        {
            offlineProbeTrack.store (-1, std::memory_order_release);
        }

        std::uint64_t beginOfflineRender() noexcept
        {
            offlinePluginFailure.store (false, std::memory_order_release);
            offlineSourceFailure.store (false, std::memory_order_release);
            auto serial = offlinePassSerial.fetch_add (1, std::memory_order_acq_rel) + 1;
            if (serial == 0)
            {
                offlinePassSerial.store (1, std::memory_order_release);
                serial = 1;
            }
            offlineRendering.store (true, std::memory_order_release);
            return serial;
        }
        // Call on the render's thread, before the device's callback runs the
        // engine again: it resets the plug-ins (see resetPluginStates).
        void endOfflineRender() noexcept;
        bool didOfflinePluginFail() const noexcept
        {
            return offlinePluginFailure.load (std::memory_order_acquire);
        }
        bool didOfflineSourceFail() const noexcept { return offlineSourceFailure.load (std::memory_order_acquire); }
        bool didOfflineRenderFail() const noexcept { return didOfflinePluginFail() || didOfflineSourceFail(); }

        // ── Message thread: rebuild from the model ────────────────────────────
        void setState (std::unique_ptr<EngineState> s);

        // How far the master output trails the timeline in the published
        // snapshot (latency compensation + negative-delay safety + master
        // inserts). An offline render that goes out through the master skips
        // this many samples so the file starts on the timeline, not late.
        int getMasterOutputLatencySamples() const noexcept
        {
            return publishedMasterOutputLatency.load (std::memory_order_acquire);
        }
        // True while a stem/freeze renders from a direct track tap, which
        // bypasses the master and its compensation padding.
        bool hasExportTrackTap() const noexcept
        {
            return exportTrackTap.load (std::memory_order_relaxed) >= 0;
        }
        void setLauncherState (std::unique_ptr<LauncherState> s) { launcherExchange.publish (std::move (s)); }
        void collectGarbage()
        {
            exchange.collectGarbage();
            previewExchange.collectGarbage();
            launcherExchange.collectGarbage();
        }

        // ── Clip launcher control (any thread; consumed at the next bar) ──────
        // Request codes in lReq: kLNone = no request, kLStop = stop the track's
        // playing slot, >= 0 = launch that scene. Feedback mirrors below.
        static constexpr int kLNone = -1, kLStop = -2;
        void launchSlot (int trackIndex, int scene) noexcept
        {
            if (trackIndex >= 0 && trackIndex < maxTracks && scene >= 0)
                lReq[(size_t) trackIndex].store (scene);
        }
        void stopLauncherTrack (int trackIndex) noexcept
        {
            if (trackIndex >= 0 && trackIndex < maxTracks)
                lReq[(size_t) trackIndex].store (kLStop);
        }
        void stopAllLauncher() noexcept
        {
            for (auto& r : lReq) r.store (kLStop);
        }

        // Launch quantization: 0 = next bar (default), 1 = next beat, 2 = instant.
        void setLaunchQuantum (int q) noexcept { launchQuantum.store (juce::jlimit (0, 2, q)); }
        int  getLaunchQuantum() const noexcept { return launchQuantum.load(); }

        // UI feedback: what's playing / queued per track + loop position 0..1.
        int   getLauncherPlaying (int t) const noexcept
            { return t >= 0 && t < maxTracks ? lPlayingA[(size_t) t].load() : kLNone; }
        int   getLauncherQueued (int t) const noexcept
            { return t >= 0 && t < maxTracks ? lQueuedA[(size_t) t].load() : kLNone; }
        float getLauncherPos01 (int t) const noexcept
            { return t >= 0 && t < maxTracks ? lPosA[(size_t) t].load() : 0.0f; }

        // ── Message thread: transport ─────────────────────────────────────────
        void play() noexcept                    { playing.store (true); }
        void stop() noexcept                    { playing.store (false); inCountIn.store (false); }

        // MIDI panic: on the next audio block, kill every internal synth voice and
        // send all-notes-off + all-sound-off to every hosted instrument (stuck
        // notes from plugins, controllers or the computer keyboard go silent).
        void panic() noexcept                   { panicRequested.store (true); }
        bool isPlaying() const noexcept         { return playing.load(); }

        void seekSeconds (double t) noexcept    { seekRequest.store (juce::jmax (0.0, t)); }

        // Loop/cycle region (seconds). While on + playing, the playhead wraps
        // back to start when it reaches end.
        bool   getLoopOn() const noexcept           { return loopOn.load(); }
        double getLoopStartSeconds() const noexcept { return loopStartSec.load(); }
        double getLoopEndSeconds() const noexcept   { return loopEndSec.load(); }

        void setLoop (bool on, double startSec, double endSec) noexcept
        {
            loopStartSec.store (startSec);
            loopEndSec.store (endSec);
            loopOn.store (on);
        }

        // Auto-punch: while recording with punch on, input is only captured while
        // the playhead is inside [startSec, endSec) — the transport monitors
        // outside it. (Single pass: it won't re-capture on a later loop round.)
        void setPunch (bool on, double startSec, double endSec) noexcept
        {
            punchStartSec.store (startSec);
            punchEndSec.store (endSec);
            punchOn.store (on);
        }
        bool isPunchEnabled() const noexcept { return punchOn.load(); }

        // Project tempo (so hosted plugins — e.g. the arpeggiator — can sync).
        void setBpm (double b) noexcept { bpm.store (b); }

        // Metronome: a click on each beat while playing (audio in process()).
        void setMetronome (bool on) noexcept { metronomeOn.store (on); }
        bool getMetronome() const noexcept { return metronomeOn.load(); }
        void setMetronomeSubdivision (int n) noexcept
        {
            metronomeSubdivision.store (juce::jlimit (1, 4, n), std::memory_order_relaxed);
        }
        int getMetronomeSubdivision() const noexcept
        {
            return metronomeSubdivision.load (std::memory_order_relaxed);
        }
        void setMetronomeLevelDb (float dB) noexcept
        {
            metronomeLevelDb.store (juce::jlimit (-36.0f, 6.0f, dB),
                                    std::memory_order_relaxed);
        }
        float getMetronomeLevelDb() const noexcept
        {
            return metronomeLevelDb.load (std::memory_order_relaxed);
        }
        void setMetronomeToCue (bool on) noexcept
        {
            metronomeToCue.store (on, std::memory_order_relaxed);
        }
        bool getMetronomeToCue() const noexcept
        {
            return metronomeToCue.load (std::memory_order_relaxed);
        }
        void setTimeSig (int num, int den) noexcept { tsNum.store (num); tsDen.store (den); }

        // Count-in / pre-roll: N bars of clicks before recording actually starts.
        // The message thread sets inCountIn first (so capture is gated immediately)
        // then requests the pre-roll; the audio thread runs the countdown.
        void setCountInBars (int n) noexcept   { countInBars.store (juce::jmax (0, n)); }
        int  getCountInBars() const noexcept   { return countInBars.load(); }
        void requestCountIn() noexcept         { inCountIn.store (true); countInStartReq.store (countInBars.load()); }
        bool isCountingIn() const noexcept     { return inCountIn.load(); }

        // The play-head handed to every hosted instrument/MIDI-FX instance; the
        // engine refreshes its position each block (see process()).
        juce::AudioPlayHead* pluginPlayHead() noexcept { return &enginePlayHead; }
        // A seek the audio thread has not picked up yet is where the playhead
        // is going: report that, not the position it is leaving (an agent's
        // locate-then-play read back the old position).
        double getPlayheadSeconds() const noexcept
        {
            const double pending = seekRequest.load();
            return pending >= 0.0 ? pending : playheadSeconds.load();
        }

        void setMasterGainDb (float dB) noexcept { masterGainDb.store (dB); }

        // Pan law for every track's pan control. Message thread sets it, the
        // audio thread reads it once per block - a plain enum, no allocation.
        void setPanLaw (dsp::PanLaw law) noexcept { panLawAtomic.store (law, std::memory_order_relaxed); }
        dsp::PanLaw getPanLaw() const noexcept    { return panLawAtomic.load (std::memory_order_relaxed); }

        // ── Any thread: live MIDI input (lock-free) ───────────────────────────
        // From the on-screen keyboard (message thread) or a controller (MIDI
        // thread) straight to the audio thread. Events play on the target
        // track's synth at the next block.
        void setLiveTargetTrack (int trackIndex) noexcept { liveTarget.store (trackIndex); }

        void pushLiveMessage (const juce::MidiMessage& message) noexcept
        {
            const int bytes = message.getRawDataSize();
            if (bytes < 1 || bytes > 3) return; // live path carries channel voice messages
            int s1, n1, s2, n2;
            liveFifo.prepareToWrite (1, s1, n1, s2, n2);
            if (n1 > 0)
            {
                auto& event = liveEvents[(size_t) s1];
                event.size = (uint8_t) bytes;
                event.data = { 0, 0, 0 };
                for (int i = 0; i < bytes; ++i)
                    event.data[(size_t) i] = message.getRawData()[i];
                liveFifo.finishedWrite (1);
            }
            else
            {
                // Full FIFO: drop the event — never block a realtime-ish
                // thread — but FLAG it so the UI can tell the user notes were
                // lost instead of failing silently.
                liveOverflowed.store (true);
            }
        }

        void pushLiveEvent (int note, float velocity, bool isOn, int channel = 1) noexcept
        {
            pushLiveMessage (isOn
                ? juce::MidiMessage::noteOn (juce::jlimit (1, 16, channel), note, velocity)
                : juce::MidiMessage::noteOff (juce::jlimit (1, 16, channel), note));
        }

        // Latched "live MIDI events were dropped" flag; reading clears it.
        bool hadLiveOverflow() noexcept { return liveOverflowed.exchange (false); }

        // ── Message thread: recording ─────────────────────────────────────────
        // The audio thread pushes input into a lock-free ring; the message
        // thread pops it (popRecorded) and streams it to disk. File I/O never
        // happens here — that's the TakeRecorder's job, off the audio thread.
        void startRecording() noexcept
        {
            // Invalidate any callback that observed the previous take before
            // it had time to publish into a FIFO, then wait for writers that
            // already committed to that generation. Resetting an AbstractFifo
            // while its audio-thread producer is inside it is not safe.
            recording.store (false, std::memory_order_release);
            recordingGeneration.fetch_add (1, std::memory_order_acq_rel);
            while (recordIoWriters.load (std::memory_order_acquire) > 0)
                juce::Thread::yield();
            recordOverflowed.store (false);
            // A cancelled/aborted take may not have a writer attached to drain
            // the shared rings. A new take must always begin at an empty FIFO.
            recordFifo.reset();
            resampleFifo.reset();
            recordCapturedSamples.store (0, std::memory_order_relaxed);
            recordLoopBoundaryCount.store (0, std::memory_order_relaxed);
            for (auto& latency : resampleLatencyA)
                latency.store (0, std::memory_order_relaxed);
            recordCaptureActive.store (false, std::memory_order_release);
            recording.store (true, std::memory_order_release);
        }
        void stopRecording() noexcept
        {
            recording.store (false, std::memory_order_release);
            recordingGeneration.fetch_add (1, std::memory_order_acq_rel);
            while (recordIoWriters.load (std::memory_order_acquire) > 0)
                juce::Thread::yield();
            recordCaptureActive.store (false, std::memory_order_release);
        }
        bool isRecording() const noexcept       { return recording.load(); }
        // True only while the current input block belongs to the take. Unlike
        // isRecording(), this excludes count-in and the area outside auto-punch.
        bool isRecordCaptureActive() const noexcept
        {
            return recordCaptureActive.load (std::memory_order_acquire);
        }

        // A hardware bounce must keep the live device callback running: the
        // project leaves through the interface and the returned analogue/digital
        // signal is captured here. It shares the already preallocated input
        // ring, but stays independent of armed-track recording, punch and
        // count-in state.
        void startRealtimeBounceCapture() noexcept
        {
            recordOverflowed.store (false);
            recordFifo.reset();
            realtimeBounceCapture.store (true, std::memory_order_release);
        }
        void stopRealtimeBounceCapture() noexcept
        {
            realtimeBounceCapture.store (false, std::memory_order_release);
        }
        bool isRealtimeBounceCapturing() const noexcept
        {
            return realtimeBounceCapture.load (std::memory_order_acquire);
        }

        // Where (in timeline seconds) the first recorded sample landed.
        double getRecordStartSeconds() const noexcept
        {
            return (double) recordStartSample.load() / sampleRate;
        }
        juce::int64 getRecordCapturedSamples() const noexcept
        {
            return recordCapturedSamples.load (std::memory_order_acquire);
        }

        // Monitor = hear the live input while a track is armed.
        void setMonitoring (bool on) noexcept   { monitorInput.store (on); }
        bool isMonitoring() const noexcept      { return monitorInput.load(); }
        void setLowLatencyMonitoring (bool on) noexcept
        {
            lowLatencyMonitoring.store (on, std::memory_order_relaxed);
        }
        bool isLowLatencyMonitoring() const noexcept
        {
            return lowLatencyMonitoring.load (std::memory_order_relaxed);
        }
        // MESSAGE THREAD. Publishes a small fixed route list through atomics;
        // captureInput mixes those armed inputs into its preallocated stereo
        // monitor scratch without reading the project or taking a lock.
        void setMonitorInputRoutes (const std::vector<MonitorInputRoute>& routes) noexcept;

        // Internal bus/master recording uses its own bounded stereo-lane ring,
        // so hardware-input capture remains independent. Route indices live in
        // the immutable EngineState so graph rebuilds and route remaps are one
        // coherent audio-thread snapshot.
        int popResampled (juce::AudioBuffer<float>& dest);
        int getResampleLatencySamples (int slot) const noexcept
        {
            return slot >= 0 && slot < maxResampleTargets
                ? resampleLatencyA[(size_t) slot].load (std::memory_order_relaxed) : 0;
        }

        // MESSAGE THREAD. Pops up to dest.getNumSamples() captured samples
        // into dest; returns how many were popped.
        int popRecorded (juce::AudioBuffer<float>& dest);

        // Sample offsets where cycle recording wrapped into a new pass. The
        // audio thread writes a fixed atomic array; the message thread copies
        // it only after stopRecording(), so no callback allocation is needed.
        std::vector<juce::int64> getRecordLoopBoundaries() const
        {
            const int count = juce::jlimit (
                0, maxRecordLoopBoundaries,
                recordLoopBoundaryCount.load (std::memory_order_acquire));
            std::vector<juce::int64> result;
            result.reserve ((size_t) count);
            for (int i = 0; i < count; ++i)
                result.push_back (recordLoopBoundaries[(size_t) i].load (
                    std::memory_order_relaxed));
            return result;
        }

        bool hadRecordOverflow() const noexcept { return recordOverflowed.load(); }

        // ── Message thread: loopback latency calibration ──────────────────────
        // While calibrating, the audio thread plays a short tone burst at a
        // KNOWN sample position on its own counter and captures input into the
        // record ring from the same counter's zero. Both happen in the same
        // callback, so (burst position found in capture) − (position played)
        // IS the true round-trip latency, sample-accurate — no trusting the
        // driver's reported numbers. Caller pops via popRecorded() and scans.
        void startCalibration() noexcept        { calibrating.store (true); }
        void stopCalibration() noexcept         { calibrating.store (false); }
        bool isCalibrating() const noexcept     { return calibrating.load(); }

        // Where the burst is injected, in samples since calibration start.
        int getCalibrationImpulseSample() const noexcept
        {
            return (int) (0.25 * sampleRate);
        }
        static constexpr double calibrationBurstSeconds = 0.005;   // 5 ms, 1 kHz

        // ── Message thread: browser audition ──────────────────────────────────
        // Plays the sample once, independent of the transport; a new call
        // replaces the previous preview (auto-stop on next selection).
        void startPreview (std::shared_ptr<const LoadedSample> sample, double speed = 1.0)
        {
            previewExchange.publish (std::make_unique<PreviewState> (
                PreviewState { std::move (sample), speed }));
        }
        void stopPreview()      { startPreview (nullptr); }

        // Preview volume, linear 0..1. Default 0.5 (~-6 dB): polite next to a
        // running mix, loud enough to judge a sample.
        void setPreviewGain (float g) noexcept { previewGainA.store (juce::jlimit (0.0f, 1.0f, g), std::memory_order_relaxed); }
        float getPreviewGain() const noexcept  { return previewGainA.load (std::memory_order_relaxed); }

        // ── Message thread: meters (block peak, post-gain; UI adds decay) ─────
        float getTrackPeak (int trackIndex) const noexcept
        {
            return trackIndex >= 0 && trackIndex < maxTracks
                     ? trackPeaks[(size_t) trackIndex].load() : 0.0f;
        }
        float getTrackRms (int trackIndex) const noexcept
        {
            return trackIndex >= 0 && trackIndex < maxTracks
                     ? trackRms[(size_t) trackIndex].load() : 0.0f;
        }
        // ── Clip / overload latch ─────────────────────────────────────────────
        // Sticky, because the UI samples the meters ~30x a second and a digital
        // overload can be a handful of samples: a peak reading would miss it.
        // The audio thread only ever SETS these; the UI clears them on click.
        bool getTrackClipped (int trackIndex) const noexcept
        {
            return trackIndex >= 0 && trackIndex < maxTracks
                     && trackClipped[(size_t) trackIndex].load (std::memory_order_relaxed);
        }
        void clearTrackClipped (int trackIndex) noexcept
        {
            if (trackIndex >= 0 && trackIndex < maxTracks)
                trackClipped[(size_t) trackIndex].store (false, std::memory_order_relaxed);
        }
        bool getMasterClipped() const noexcept { return masterClipped.load (std::memory_order_relaxed); }
        void clearMasterClipped() noexcept     { masterClipped.store (false, std::memory_order_relaxed); }

        float getMasterPeak() const noexcept    { return masterPeak.load(); }
        float getMasterPeakL() const noexcept   { return masterPeakL.load(); }
        float getMasterPeakR() const noexcept   { return masterPeakR.load(); }

        // EBU-style K-weighted master loudness. Integrated uses an absolute
        // -70 LUFS gate plus the standard relative -10 LU gate; LRA samples
        // the 3-second reading and reports its gated 10th..95th percentile.
        float getMomentaryLufs() const noexcept { return momentaryLufs.load(); }
        float getShortTermLufs() const noexcept { return shortTermLufs.load(); }
        float getIntegratedLufs() const noexcept { return integratedLufs.load(); }
        float getLoudnessRange() const noexcept { return loudnessRange.load(); }
        float getMasterVuL() const noexcept { return masterVuL.load (std::memory_order_relaxed); }
        float getMasterVuR() const noexcept { return masterVuR.load (std::memory_order_relaxed); }
        static constexpr float masterVuReferenceDbfs = -18.0f;
        void resetProgramLoudness() noexcept
        {
            loudnessResetRequested.store (true, std::memory_order_release);
        }
        // Every loudness reading, momentary and short-term included: after an
        // offline render ran through the meters, none of them describes audio
        // anyone heard.
        void resetAllLoudness() noexcept
        {
            allLoudnessResetRequested.store (true, std::memory_order_release);
        }

    private:
        static constexpr int maxRenderWorkers = 7;

        struct TrackRenderScratch
        {
            juce::AudioBuffer<float> pluginBus;
            juce::MidiBuffer midi;
            juce::MidiBuffer release;   // note-offs built for an instrument (pre-sized)
            juce::MidiBuffer plugin;    // the copy of midi one plug-in is given (pre-sized)
        };

        class RenderWorker;
        using RenderJobInvoke = void (*) (void*, int, TrackRenderScratch&);
        void startRenderWorkers (int maxBlockSize);
        void stopRenderWorkers();
        void runRenderWorker (int workerIndex);
        void dispatchRenderLevel (const int* tracks, int count,
                                  void* jobObject, RenderJobInvoke) noexcept;

        void renderClip (const ClipVoice&, juce::AudioBuffer<float>&, double blockStartSec);
        void renderPreview (juce::AudioBuffer<float>&);
        void noteDiskMiss (const std::shared_ptr<const LoadedSample>&) noexcept;
        void renderCalibrationBurst (juce::AudioBuffer<float>&);
        void renderMetronome (juce::AudioBuffer<float>&, int numSamples,
                              juce::int64 basePos, const EngineState*,
                              bool always = false);   // beat click

        RealtimeStateExchange<EngineState> exchange;
        RealtimeStateExchange<PreviewState> previewExchange;
        RealtimeStateExchange<LauncherState> launcherExchange;

        // ── Clip launcher state ──────────────────────────────────────────────
        // Requests + UI mirrors are atomics; the play state itself (scene, loop
        // position, note cursor) is audio-thread-only.
        std::atomic<int> launchQuantum { 0 };                  // 0 bar / 1 beat / 2 instant
        std::array<std::atomic<int>,   maxTracks> lReq;        // kLNone / kLStop / scene
        std::array<std::atomic<int>,   maxTracks> lPlayingA;   // mirror for the UI
        std::array<std::atomic<int>,   maxTracks> lQueuedA;
        std::array<std::atomic<float>, maxTracks> lPosA;
        std::array<int,    maxTracks> lPlaying {};             // scene or kLNone
        std::array<int,    maxTracks> lQueued {};              // scene / kLStop / kLNone
        std::array<double, maxTracks> lPosSamples {};          // loop position (samples)
        std::array<int,    maxTracks> lNoteCursor {};          // next MIDI note to fire
        std::array<int,    maxTracks> lCcCursor {};            // next slot expression event
        std::array<int,    maxTracks> lLoopRepetition {};      // conditional/probability pass
        std::array<int,    maxTracks> lFollowLoopCount {};     // loops since last follow attempt
        std::array<juce::uint32, maxTracks> lFollowSequence {};// deterministic chance/random attempt
        std::array<bool,   maxTracks> lPreviousFired {};       // previous eligible launcher note
        std::array<int,    maxTracks> lConditionGroup {};      // cached ratchet gate group
        std::array<bool,   maxTracks> lConditionGroupFired {};
        std::array<int,    maxTracks> lConditionPass {};       // previous-note scope within content loops
        // Session/Arrangement: while a launcher clip is playing on a track
        // (lPlaying != kLNone) that track's TIMELINE (arrangement) content is
        // muted - the session clip owns the track. Tracks the previous-block
        // state so we can silence held timeline notes on the take-over edge.
        std::array<bool,   maxTracks> sessionOwnedPrev {};

        // Renders one track's launcher voice into `view` (audio slots) and/or
        // fires its MIDI (built-in synth when no instrument; midiScratch events
        // otherwise). Called inside the per-track render loop.
        void renderLauncherTrack (int t, const LauncherState* ls, const EngineState*,
                                  juce::AudioBuffer<float>& view, int numSamples,
                                  juce::int64 basePos, bool useBuiltinSynth,
                                  bool feedMidiBuffer, juce::MidiBuffer& midi);

        const PreviewState* lastPreviewState = nullptr;    // audio thread only
        double previewPosition = 0.0;                      // source samples

        std::atomic<bool>   playing         { false };
        std::atomic<double> seekRequest     { -1.0 };   // < 0 = no request
        std::atomic<double> playheadSeconds { 0.0 };    // audio → UI readback
        std::atomic<float>  masterGainDb    { -12.0f };

        std::atomic<bool>   loopOn       { false };     // loop/cycle region
        std::atomic<double> loopStartSec { 0.0 };
        std::atomic<double> loopEndSec   { 0.0 };

        std::atomic<bool>   punchOn       { false };    // auto-punch record region
        std::atomic<double> punchStartSec { 0.0 };
        std::atomic<double> punchEndSec   { 0.0 };

        std::atomic<double> bpm          { 120.0 };

        // Metronome state. The ticks are PRE-RENDERED in prepare() (noise
        // transient + damped partials); the audio thread just reads samples.
        std::atomic<bool> metronomeOn { false };
        std::atomic<int>  tsNum { 4 };
        std::atomic<int>  tsDen { 4 };
        std::atomic<int> metronomeSubdivision { 1 }; // pulses per notated beat
        std::atomic<float> metronomeLevelDb { 0.0f };
        std::atomic<bool> metronomeToCue { false };
        int    lastClickPulse = -1;      // last subdivision pulse that fired
        int    clickSample   = -1;       // read position into the current tick (<0 = idle)
        int    clickKind     = 0;        // 0 subdivision, 1 beat, 2 downbeat
        juce::AudioBuffer<float> clickDown, clickOff, clickSubdivision;

        // Count-in / pre-roll. countInBars is the setting; a record start sets
        // inCountIn + countInStartReq, the audio thread runs the countdown.
        std::atomic<int>  countInBars     { 0 };
        std::atomic<int>  countInStartReq { 0 };   // message → audio: begin a pre-roll of N bars
        std::atomic<bool> inCountIn       { false };
        int          countInLeft = 0;              // audio thread: samples of pre-roll remaining
        juce::int64  countInPos  = 0;              // audio thread: metronome clock during pre-roll

        // A minimal play-head: the engine writes `info` each block (audio
        // thread); plugins read it via getPlayHead()->getPosition().
        struct EnginePlayHead : juce::AudioPlayHead
        {
            PositionInfo info;
            juce::Optional<PositionInfo> getPosition() const override { return info; }
        };
        EnginePlayHead enginePlayHead;

        // Meter tap point: false = post-fader (default, "what am I hearing"),
        // true = pre-fader ("what is the track producing" - gain-staging view).
        // The clip latch always watches POST-fader, because clipping is about
        // the level actually leaving the track.
        std::atomic<bool> preFaderMetersA { false };

        // ── Monitor section ──────────────────────────────────────────────────
        // Shapes ONLY what leaves the device: applied after every meter and
        // the LUFS tap, so the read-outs keep showing the true mix while you
        // listen to it folded to mono, dimmed, or one side at a time. Not
        // project state, and the offline render parks it (like the loop) so a
        // bounce can never come out mono because a button was lit.
        // ── Performance ──────────────────────────────────────────────────────
        // Wall-clock time spent in process() as a fraction of the block's
        // real-time budget. Measured with high-resolution ticks (no allocation,
        // no locking - safe in the callback) and smoothed, because a raw
        // per-block figure jitters far too hard to read.
        std::atomic<float> cpuLoad { 0.0f };
        // Blocks that overran their budget. Sticky like the clip latch: a
        // dropout lasts microseconds and would fall between UI frames.
        std::atomic<int> overrunCount { 0 };
        // Callbacks in which at least one streamed page was not ready. Counted
        // once per block even if several voices/channels hit the same miss.
        std::atomic<int> diskDropoutCount { 0 };
        std::atomic<bool> diskMissThisBlock { false };
        // Maximum adaptive stream-cache protection observed in the current
        // graph. A separate working atomic allows parallel track renderers to
        // contribute without publishing a transient zero to the UI.
        std::atomic<int> diskProtectionThisBlock { 0 };
        std::atomic<int> diskProtectionLevel { 0 };

        std::atomic<float> masterCorrelation { 1.0f };   // L/R phase correlation, per block

        // True peak: the highest value the signal reaches BETWEEN samples, which
        // is what a converter actually has to reproduce. A sample-peak meter can
        // read -0.1 dB on material that overloads a D/A by a dB, which is the
        // classic "it clipped on export but the meter was fine" surprise.
        //
        // 4x with a cheap 4-point interpolation rather than the offline
        // windowed-sinc: the offline path can afford accuracy, the audio thread
        // cannot, and a slightly conservative live figure is still far better
        // than sample peak. Latched like the clip LED.
        std::atomic<float> masterTruePeak { 0.0f };

        // Goniometer feed: a small ring of recent L/R pairs, written by the
        // audio thread and read by the UI. Lock-free by construction - a torn
        // read costs one wrong dot in a scatter of hundreds, which is invisible,
        // so it does not justify a FIFO.
        static constexpr int gonioSize = 512;
        std::array<std::atomic<float>, gonioSize> gonioL {}, gonioR {};
        std::atomic<int> gonioWrite { 0 };
        std::array<std::atomic<float>, tunerSize> tunerRing {};
        std::atomic<int> tunerWrite { 0 };
        std::atomic<float> previewGainA { 0.5f };        // browser audition volume

        std::atomic<bool> monitorMonoA { false };
        std::atomic<bool> monitorDimA  { false };
        std::atomic<int>  monitorSoloA { 0 };      // 0 both, 1 left, 2 right
        std::atomic<bool>  monitorReferenceA { false };
        std::atomic<float> monitorReferenceDbA { -20.0f };
        std::atomic<float> cueGainDb { 0.0f };

        std::array<std::atomic<float>, maxTracks> trackPeaks {};
        std::array<std::atomic<bool>,  maxTracks> trackClipped {};
        std::atomic<bool> masterClipped { false };
        std::atomic<dsp::PanLaw> panLawAtomic { dsp::PanLaw::minus3 };
        std::array<std::atomic<float>, maxTracks> trackRms {};
        std::atomic<float> masterPeak  { 0.0f };
        std::atomic<float> masterPeakL { 0.0f };
        std::atomic<float> masterPeakR { 0.0f };

        // Program metering: LUFS plus calibrated stereo VU ballistics.
        void updateLoudness (const juce::AudioBuffer<float>&, int numSamples) noexcept;
        void resetLoudnessState() noexcept;
        void resetPluginStates (const EngineState&) noexcept;
        void resetProgramLoudnessState() noexcept;
        void updateIntegratedLoudness (float windowLufs) noexcept;
        void updateLoudnessRange (float shortLufs) noexcept;
        std::array<dsp::Biquad, 2> kShelf, kHpf;   // per channel
        static constexpr int loudnessBinCount = 801; // -70.0 .. +10.0 in 0.1 LU bins
        std::array<juce::uint32, loudnessBinCount> integratedHistogram {};
        std::array<juce::uint32, loudnessBinCount> lraHistogram {};
        double lufsMeanSq = 0.0, shortTermMeanSq = 0.0;
        double loudnessGateEnergy = 0.0;
        juce::int64 loudnessGateSamples = 0;
        juce::int64 shortTermSamplesSeen = 0;
        juce::int64 lraSamplesUntilSnapshot = 0;
        std::atomic<bool> loudnessResetRequested { false };
        std::atomic<bool> allLoudnessResetRequested { false };
        std::atomic<float> momentaryLufs { -70.0f };
        std::atomic<float> shortTermLufs { -70.0f };
        std::atomic<float> integratedLufs { -70.0f };
        std::atomic<float> loudnessRange { 0.0f };

        // Stereo VU ballistics. Two cascaded poles approximate the mechanical
        // needle's 300 ms rise; the stored values are linear RMS-equivalent.
        std::array<double, 2> vuPole1 {}, vuPole2 {};
        double vuCoefficient = 0.0;
        std::atomic<float> masterVuL { 0.0f }, masterVuR { 0.0f };

        double      sampleRate      = 44100.0;
        juce::int64 playheadSamples = 0;                // audio thread only

        std::vector<juce::AudioBuffer<float>> trackBuffers;   // one per track slot
        std::vector<juce::AudioBuffer<float>> preFaderBuffers;
        std::vector<juce::AudioBuffer<float>> exportPreFaderBuffers; // raw, before PDC/manual delay
        std::vector<juce::AudioBuffer<float>> postFaderBuffers;
        std::vector<juce::AudioBuffer<float>> sidechainBuffers; // post-fader, before PDC delay
        std::vector<juce::AudioBuffer<float>> pluginAuxBuffers;
        std::atomic<int> exportTrackTap { -1 };
        std::atomic<int> publishedMasterOutputLatency { 0 };
        std::atomic<bool> exportTrackTapPreFader { false };
        std::atomic<int> exportTrackTapLatency { 0 };
        std::atomic<int> offlineProbeTrack { -1 };
        std::atomic<int> offlineProbeNote { 60 };
        std::atomic<int> offlineProbeVelocity { 100 };
        std::atomic<juce::int64> offlineProbeOnSample { 0 };
        std::atomic<juce::int64> offlineProbeOffSample { 1 };
        std::atomic<bool> offlineRendering { false };
        std::atomic<bool> offlineSourceFailure { false };
        std::atomic<bool> offlinePluginFailure { false };
        std::atomic<std::uint64_t> offlinePassSerial { 0 };
        juce::AudioBuffer<float> pluginBusScratch;              // all plugin buses, preallocated
        juce::AudioBuffer<float> pflBus;                      // pre-fade listen sum
        juce::SmoothedValue<float> cueGain;
        std::array<SimpleSynth, maxTracks> synths;            // midi track voices
        static constexpr int maxTrackModulators = 16;
        std::array<std::array<float, maxTrackModulators>, maxTracks> modFollowerStates {};

        // Per-track scheduled MIDI for plugin instruments (pre-sized; clearing
        // doesn't free). One buffer reused across tracks within a block.
        juce::MidiBuffer midiScratch;

        // Notes the engine has sent into each track's instrument, after its
        // MIDI effects (HeldNoteTracker.h), and an identity for the enabled
        // MIDI-effect chain + instrument that received them. Stop, panic,
        // bypassing the instrument or changing the chain in front of it ends
        // exactly these notes; relying on a channel-1 all-notes-off left notes
        // hanging in instruments that ignore it and on every other channel.
        std::array<HeldNoteTracker, maxTracks> instrumentHeld;
        std::array<HeldNoteTracker, maxTracks> audioFxHeld;
        std::array<std::uintptr_t, maxTracks> instrumentChainSignature {};

        // External hardware MIDI output: per-track pre-allocated scratch buffers
        // written during renderTrackNode and drained serially on the main audio
        // thread into externalMidiSink.
        std::atomic<ExternalMidiSink*> externalMidiSink { nullptr };
        std::array<juce::MidiBuffer, maxTracks> externalMidiOutScratch;
        std::array<juce::MidiBuffer, maxTracks> externalMidiReleaseScratch;
        std::array<int, maxTracks> externalMidiReleasePort {};
        std::array<int, maxTracks> externalMidiReleaseChannel {};
        std::array<HeldNoteTracker, maxTracks> externalMidiHeld;
        std::array<int, maxTracks> externalMidiPortSeen {};
        std::array<int, maxTracks> externalMidiChannelSeen {};

        // External hardware audio inserts + round-trip Ping state (all
        // pre-allocated in prepare(), zero audio-thread allocation).
        juce::AudioBuffer<float> hardwareInputScratch;
        int hardwareInputCapturedChannels = 0;                // audio thread only
        std::vector<juce::AudioBuffer<float>> hardwareSendScratch;
        std::array<bool, maxTracks> hardwareSendActive {};    // audio thread only

        std::atomic<bool>  hwPingStartReq  { false };
        std::atomic<bool>  hwPingCancelReq { false };
        std::atomic<int>   hwPingOutChA    { -1 };
        std::atomic<int>   hwPingInChA     { -1 };
        std::atomic<int>   hwPingStateA    { 0 };
        std::atomic<int>   hwPingLatencyA  { 0 };
        std::atomic<float> hwPingPeakA     { 0.0f };
        bool  hwPingActive = false;                           // audio thread only
        bool  hwPingEmitted = false;                          // audio thread only
        int   hwPingOutCh = -1;                               // audio thread only
        int   hwPingInCh = -1;                                // audio thread only
        int   hwPingElapsed = 0;                              // audio thread only
        int   hwPingMaxWindow = 12000;                        // audio thread only
        bool  hwPingDetectingPeak = false;                    // audio thread only
        int   hwPingCandidateStart = 0;                       // audio thread only
        int   hwPingCandidateSamples = 0;                     // audio thread only
        float hwPingCandidatePeak = 0.0f;                     // audio thread only
        std::array<float, 16> hwPingCandidateBuf {};          // audio thread only
        void processHardwarePing (juce::AudioBuffer<float>* deviceOutput,
                                  int mainOffset, int mainChannels,
                                  const juce::AudioBuffer<float>* cueOutput,
                                  int cueOffset, int numSamples) noexcept;

        std::array<TrackRenderScratch, maxRenderWorkers + 1> renderScratch;
        std::array<std::unique_ptr<RenderWorker>, maxRenderWorkers> renderWorkers;
        std::atomic<int> renderWorkerCount { 0 };
        // Linux: each worker's system thread id, and whether their realtime
        // scheduling has to be checked before they are relied on.
        std::array<std::atomic<int>, maxRenderWorkers> renderWorkerThreadIds {};
        std::atomic<bool> workersWatchedForRealtime { false };
        juce::uint32 realtimeRetryNotBefore = 0;   // message thread only
        std::atomic<bool> renderWorkerStartFailed { false };
        int preparedMaxBlockSize = 0;
        std::atomic<bool> multicoreEnabled { true };
        std::atomic<int> lastParallelNodeCount { 0 };
        std::atomic<int> renderJobNext { 0 };
        std::atomic<int> renderJobRemaining { 0 };
        std::atomic<int> renderWorkersRemaining { 0 };
        const int* renderJobTracks = nullptr;
        int renderJobCount = 0;
        void* renderJobObject = nullptr;
        RenderJobInvoke renderJobInvoke = nullptr;

        // PDC/manual timing: one pre-allocated four-channel ring per track.
        // Channels 0/1 carry post-fader audio; 2/3 carry the matching pre-fader
        // tap so sends/PFL follow the same timing without delaying Freeze input.
        std::vector<juce::AudioBuffer<float>> pdcRings;

        // Track 0's buffer doubles as scratch when the track loop isn't
        // running (stopped-path live playing, stop-edge flushes).
        float* const* scratchPtr() noexcept
        {
            return trackBuffers.empty() ? nullptr
                                        : trackBuffers[0].getArrayOfWritePointers();
        }

        std::array<int, maxTracks> pdcWritePos {};
        std::array<int, maxTracks> pdcValidSamples {};
        std::array<int, maxTracks> publishedTimingDelays {};
        std::array<juce::int64, maxTracks> publishedTimingIdentities {};
        std::array<juce::int64, maxTracks> audioTrackIdentities {}; // audio thread only
        int publishedTimingTrackCount = -1;     // message-thread snapshot bookkeeping
        std::atomic<bool> timingDelayResetRequested { true };
        void applyPdcDelay (int trackIndex, juce::AudioBuffer<float>&,
                            juce::AudioBuffer<float>& preFader,
                            int delaySamples, int numSamples);

        // Live MIDI events: producer (UI/MIDI thread) → consumer (audio thread).
        struct LiveEvent
        {
            std::array<uint8_t, 3> data {};
            uint8_t size = 0;
            juce::MidiMessage message() const noexcept
            {
                return juce::MidiMessage (data.data(), (int) size, 0.0);
            }
        };
        juce::AbstractFifo liveFifo { 512 };
        std::array<LiveEvent, 512> liveEvents {};
        std::atomic<int> liveTarget { -1 };
        std::array<LiveEvent, 512> liveBatch {};   // audio thread: this block's events
        int liveBatchCount = 0;

        // Per-pitch route table (audio thread only): which track received each
        // live note-on. Note-offs follow it, so switching the target track while
        // a key is held releases the note on the ORIGINAL track instead of
        // leaving it stuck (the off used to go to the new target).
        std::array<int, 16 * 128> liveNoteRoute {}; // per member-channel + pitch; -1 = not held
        std::array<int, 512> liveBatchRoute {};    // resolved route per batch event

        // MPE zone setup is resent when either the immutable config or hosted
        // instrument changes, never once per audio block.
        std::array<uint32_t, maxTracks> mpeConfigSeen {};
        std::array<juce::AudioProcessor*, maxTracks> mpeInstrumentSeen {};

        // Scheduled note-offs for plugin instruments (clip notes span blocks).
        // The channel rides along with the note, because a note-off on the
        // wrong channel leaves the voice hanging forever.
        struct PendingOff { int note = -1; int channel = 1; juce::int64 samplesLeft = 0; };
        std::array<std::array<PendingOff, 64>, maxTracks> pendingOffs {};

        // Park a note-off in the track's pool. If the pool is full (>64 notes
        // overlapping) the soonest-to-expire slot is STOLEN: its off is emitted
        // into midiScratch right now (at `atSample`) and the slot reused —
        // slightly early release beats a stuck voice. Audio thread only.
        void releasePendingNoteIfActive (int trackIndex, int note, int channel,
                                         int atSample, juce::MidiBuffer& midi) noexcept;
        void schedulePendingOff (int trackIndex, int note, int channel,
                                 juce::int64 samplesLeft, int atSample,
                                 juce::MidiBuffer& midi) noexcept;

        // Playback edge detection so seeks/stops cut held clip notes.
        bool wasPlaying = false;                              // audio thread only
        std::uint64_t smootherOfflineSerial = 0;               // audio thread only
        bool previousBlockOffline = false;                      // audio thread only

        // Recording: audio thread writes the ring, message thread drains it.
        std::atomic<bool> recording      { false };
        std::atomic<bool> recordCaptureActive { false };
        std::atomic<juce::uint64> recordingGeneration { 0 };
        std::atomic<int> recordIoWriters { 0 };
        std::atomic<bool> realtimeBounceCapture { false };
        std::atomic<bool> monitorInput   { false };
        std::atomic<bool> lowLatencyMonitoring { true };
        std::atomic<bool> panicRequested { false };   // MIDI panic (all notes/sound off)
        std::atomic<bool> recordOverflowed { false };
        std::atomic<bool> liveOverflowed   { false };   // live-MIDI FIFO dropped events
        std::atomic<juce::int64> recordStartSample { 0 };
        static constexpr int maxRecordLoopBoundaries = 1024;
        std::atomic<juce::int64> recordCapturedSamples { 0 };
        std::array<std::atomic<juce::int64>, maxRecordLoopBoundaries>
            recordLoopBoundaries {};
        std::atomic<int> recordLoopBoundaryCount { 0 };
        bool wasRecording = false;                            // audio thread only
        bool wasRecordingRaw = false;                         // record on/off edge (ungated)
        bool punchDone = false;                               // auto-punch: captured + left the region

        std::atomic<bool> calibrating { false };
        bool wasCalibrating = false;                          // audio thread only
        juce::int64 calCounter = 0;                           // audio thread only
        juce::AbstractFifo recordFifo { 8 };                  // resized in prepare
        juce::AudioBuffer<float> recordRing;
        juce::AudioBuffer<float> monitorScratch;
        std::array<juce::AudioBuffer<float>, maxTracks> monitorTrackBuffers;
        std::array<std::atomic<int>, maxTracks> monitorRouteA {};
        std::atomic<int> monitorRouteCountA { 0 };

        juce::AbstractFifo resampleFifo { 8 };
        juce::AudioBuffer<float> resampleRing;
        std::array<std::atomic<int>, maxResampleTargets> resampleLatencyA {};
        bool captureRecordBlock = false;                    // audio thread only
        juce::uint64 captureRecordGeneration = 0;            // audio thread only

        juce::SmoothedValue<float> masterGain;
        std::array<juce::SmoothedValue<float>, maxTracks> trackGains;
        std::array<juce::SmoothedValue<float>, maxTracks> trackPans;
        std::array<juce::SmoothedValue<float>, maxTracks> trackRightPans;

        JUCE_DECLARE_NON_COPYABLE (PlaybackEngine)
    };
}
