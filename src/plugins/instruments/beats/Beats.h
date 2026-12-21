#pragma once

#include "core/PluginBase.h"
#include "core/SampleIO.h"
#include "dsp/SampleVoice.h"
#include "dsp/Reverb.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/AntialiasedNonlinearity.h"
#include "dsp/StepLocks.h"
#include "dsp/BeatPatternTiming.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace dishsoap
{
    static constexpr int kBeatsPads     = 16;
    static constexpr int kBeatsSteps    = 64;   // max pattern length
    static constexpr int kBeatsPatterns = 8;    // pattern banks
    static constexpr int kBeatsChain    = 64;   // max song-chain length

    // One sample loaded onto a pad. A pad can hold several for velocity layers
    // (loud vs soft samples) or round-robin (alternate samples to dodge the
    // machine-gun effect).
    struct PadLayer
    {
        std::shared_ptr<const juce::AudioBuffer<float>> sample;
        double sampleRate = 44100.0;
        juce::String name { "-" };
        bool starter = false;   // the built-in sound, until the user loads one
    };

    // One pad: a stack of sample layers + per-pad voice settings (reuses the
    // shared SampleVoice). Pads are one-shots; choke groups cut each other.
    struct BeatsPad
    {
        std::vector<PadLayer> layers;
        int   layerMode = 0;      // 0 single, 1 velocity, 2 round-robin
        int   rrIndex = 0;        // runtime round-robin counter (not saved)
        juce::String name { "-" };
        int   note = 36;
        float gainDb = 0.0f;
        float pan = 0.0f;
        float tune = 0.0f;
        float attack = 0.001f;
        float decay = 4.0f;
        float start01 = 0.0f, end01 = 1.0f;
        bool  reverse = false;
        int   chokeGroup = 0;
        bool  muted = false, soloed = false;
        float velSens = 1.0f;
        int   filterType = 0;     // 0 off, 1 LP, 2 HP, 3 BP
        float cutoff = 20000.0f;
        float reso = 0.0f;
        float drive = 0.0f;       // per-pad saturation (insert)
        float revSend = 0.0f;     // to the shared reverb
        float delSend = 0.0f;     // to the shared delay
        int   outputBus = 0;      // 0 = main, 1..15 = auxiliary stereo output

        bool hasSample() const { return ! layers.empty(); }
        // Choose a layer for a hit velocity (0..1) and advance round-robin.
        int  pickLayer (float vel01)
        {
            const int n = (int) layers.size();
            if (n <= 1 || layerMode == 0) return 0;
            if (layerMode == 1) return juce::jlimit (0, n - 1, (int) (vel01 * (float) n)); // velocity split
            const int idx = rrIndex % n; rrIndex = (rrIndex + 1) % n; return idx;          // round-robin
        }
    };

    // Per-hit sequencing data. Defaults exactly reproduce the legacy on/velocity
    // grid: always fire once, on-grid, at the pad's own pitch.
    struct BeatStep
    {
        bool on = false;
        juce::uint8 vel = 100;
        juce::uint8 probability = 100; // percent
        juce::uint8 ratchet = 1;       // 1..8 evenly spaced retriggers
        std::int8_t nudge = 0;         // -50..50 percent of one step
        std::int8_t pitch = 0;         // -24..24 semitones
        dsp::StepLocks locks;           // optional per-hit voice overrides
    };

    // A groovebox: 16 sample pads driven by an internal step sequencer that locks
    // to the host transport (ppq + play state) when the host is playing, or runs
    // free from its own Play button otherwise.
    class BeatsProcessor : public PluginBase,
                           public juce::ChangeBroadcaster,
                           private juce::AudioProcessorValueTreeState::Listener,
                           private juce::Timer
    {
    public:
        BeatsProcessor();
        ~BeatsProcessor() override;

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;

        // ── Editor access (message thread) ────────────────────────────────────
        BeatsPad&  pad  (int i)        { return pads[(size_t) i]; }
        BeatStep&  step (int pad, int s) { return patterns[(size_t) curEditPattern][(size_t) pad][(size_t) s]; }
        void loadPadSample (int padIndex, const juce::File&);   // replaces the starter, else adds a layer
        void clearPadLayers (int padIndex);
        void chopSample (const juce::File&, int numSlices, bool transient, int firstPad);   // slice a loop across pads
        void triggerPad (int padIndex, float velocity);   // audition (bypasses mute/solo)

        // ── Patterns + song chain (message thread) ────────────────────────────
        int  editPattern() const noexcept   { return curEditPattern; }
        int  playPattern() const noexcept   { return curPlayPattern.load (std::memory_order_relaxed); }
        int  queuedPattern() const noexcept { return queuedPat.load (std::memory_order_relaxed); }
        void selectPattern (int i)
        {
            curEditPattern = juce::jlimit (0, kBeatsPatterns - 1, i);
            editPatternAtomic.store (curEditPattern, std::memory_order_release);
            if (runningFlag.load (std::memory_order_relaxed)) queuedPat.store (curEditPattern, std::memory_order_relaxed);
            else curPlayPattern.store (curEditPattern, std::memory_order_relaxed);
            syncLengthParameterToEditPattern();
        }
        // Factory grooves: step patterns that address pads by index, so they
        // drop onto whatever kit is loaded. Loads into the current edit pattern
        // and sets the groove's own length/resolution/swing. Message thread.
        static int          getNumFactoryGrooves();
        static juce::String factoryGrooveName (int index);
        void                loadFactoryGroove (int index);

        void addToChain (int patternIndex)
        {
            const int n = songLen.load (std::memory_order_relaxed);
            if (n < kBeatsChain) { songChain[(size_t) n] = juce::jlimit (0, kBeatsPatterns - 1, patternIndex); songLen.store (n + 1, std::memory_order_relaxed); }
        }
        void clearChain() { songLen.store (0, std::memory_order_relaxed); }
        int  chainLen() const noexcept   { return songLen.load (std::memory_order_relaxed); }
        int  chainAt (int i) const       { return songChain[(size_t) juce::jlimit (0, kBeatsChain - 1, i)]; }
        int  chainPosNow() const noexcept { return chainPos.load (std::memory_order_relaxed); }
        bool songOn() const noexcept     { return songParam->load() > 0.5f; }

        int  numSteps() const          { return patternLength (curEditPattern); }
        int  patternLength (int pattern) const noexcept
        {
            return juce::jlimit (1, kBeatsSteps,
                patternLengths[(size_t) juce::jlimit (0, kBeatsPatterns - 1, pattern)]
                    .load (std::memory_order_acquire));
        }
        void setPatternLength (int pattern, int steps, bool notifyHost = true);
        int padCycleLength (int pattern, int padIndex) const noexcept
        {
            pattern = juce::jlimit (0, kBeatsPatterns - 1, pattern);
            padIndex = juce::jlimit (0, kBeatsPads - 1, padIndex);
            const int stored = padCycleLengths[(size_t) pattern][(size_t) padIndex]
                                   .load (std::memory_order_acquire);
            return stored <= 0 ? patternLength (pattern)
                               : juce::jlimit (1, patternLength (pattern), stored);
        }
        int storedPadCycleLength (int pattern, int padIndex) const noexcept
        {
            return padCycleLengths[(size_t) juce::jlimit (0, kBeatsPatterns - 1, pattern)]
                                  [(size_t) juce::jlimit (0, kBeatsPads - 1, padIndex)]
                                      .load (std::memory_order_acquire);
        }
        void setPadCycleLength (int pattern, int padIndex, int steps);
        int  stepsPerBeat() const      { static const int r[3] = { 2, 4, 8 }; return r[juce::jlimit (0, 2, (int) resoParam->load())]; }

        float consumeFlash (int i) noexcept { return padFlash[(size_t) i].exchange (0.0f, std::memory_order_relaxed); }
        int   uiStepNow() const noexcept    { return uiStep.load (std::memory_order_relaxed); }
        int   uiPadStepNow (int padIndex) const noexcept
        { return uiPadStep[(size_t) juce::jlimit (0, kBeatsPads - 1, padIndex)].load (std::memory_order_relaxed); }
        int   consumeRecordedHits() noexcept
        { return recordedHitPulse.exchange (0, std::memory_order_relaxed); }
        void flushRecordedHits(); // message thread; also called before state capture
        bool  anySolo() const noexcept;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioFormatManager formats;

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void parameterChanged (const juce::String&, float) override;
        void timerCallback() override;
        void syncLengthParameterToEditPattern();
        void applyRecordedHit (int pattern, int padIndex, int stepIndex,
                               int velocity, int nudge);
        void queueRecordedHit (int pattern, int padIndex, int stepIndex,
                               int velocity, int nudge) noexcept;
        void applyFactoryPresetExtraState (const juce::String&) override;
        void processChunk (juce::AudioBuffer<float>& chunk, const juce::MidiBuffer& midi,
                           int chunkStart, int totalSamples,
                           double bpm, double hostPpq, bool hostPlaying);
        void startPad (int padIndex, float velocity, float stepPitch = 0.0f,
                       const dsp::StepLocks* locks = nullptr);
        void renderVoices (int start, int num);     // renders each voice into its pad buffer

        struct VoiceSlot
        {
            dsp::SampleVoice voice;
            std::shared_ptr<const juce::AudioBuffer<float>> held;
            int chokeGroup = 0;
            int padIndex = 0;
            juce::uint32 age = 0;
            bool active = false;
        };

        std::array<BeatsPad, kBeatsPads> pads;
        std::array<std::array<std::array<BeatStep, kBeatsSteps>, kBeatsPads>, kBeatsPatterns> patterns;
        std::array<VoiceSlot, kBeatsPads> voices;

        // Pattern + song state.
        int curEditPattern = 0;
        std::atomic<int> editPatternAtomic { 0 };
        std::atomic<int>  curPlayPattern { 0 };
        std::atomic<int>  queuedPat { -1 };
        std::atomic<int>  chainPos { -1 };
        std::atomic<int>  songLen { 0 };
        std::atomic<bool> runningFlag { false };
        std::array<int, kBeatsChain> songChain {};
        std::array<std::atomic<float>, kBeatsPads> padFlash {};
        std::atomic<int> uiStep { -1 };
        std::array<std::atomic<int>, kBeatsPads> uiPadStep {};
        std::array<std::atomic<int>, kBeatsPatterns> patternLengths {};
        std::array<std::array<std::atomic<int>, kBeatsPads>, kBeatsPatterns> padCycleLengths {};

        // Per-pad render buffers + shared send-FX (reverb + stereo delay).
        std::array<juce::AudioBuffer<float>, kBeatsPads> padBuf;
        std::vector<std::uint8_t> panicSamples;
        std::array<std::array<dsp::AntialiasedTanh, 2>, kBeatsPads> padSaturation;
        juce::AudioBuffer<float> revBus, delBus;
        dsp::Reverb sendReverb;
        dsp::DelayLine dl[2];
        dsp::Biquad    dlTone[2];

        juce::uint32 ageCounter = 0;
        double hostRate = 44100.0;
        double internalPpq = 0.0;
        struct PendingTrigger
        {
            double ppq = 0.0;
            int pad = 0;
            float velocity = 0.0f, pitch = 0.0f;
            dsp::StepLocks locks;
        };
        std::array<PendingTrigger, 2048> pendingTriggers {};
        int pendingTriggerCount = 0;
        long lastStepScheduled = -2000000000L;
        double lastBlockEndPpq = 0.0;
        bool   wasRunning = false;
        long patternOriginStep = 0;
        long lastPatternBoundary = -2000000000L;

        struct RecordedHit
        {
            int pattern = 0, pad = 0, step = 0, velocity = 100, nudge = 0;
        };
        std::array<RecordedHit, 512> recordedHitQueue {};
        std::atomic<unsigned int> recordedWrite { 0 }, recordedRead { 0 };
        struct UiTrigger { int pad = 0; float velocity = 0.8f; };
        std::array<UiTrigger, 64> uiTriggerQueue {};
        std::atomic<unsigned int> uiTriggerWrite { 0 }, uiTriggerRead { 0 };
        int preparedBlockSize = 0;
        std::atomic<int> recordedHitPulse { 0 };
        std::atomic<double> publishedPpq { 0.0 };
        std::atomic<double> publishedOriginPpq { 0.0 };

        std::atomic<float>* levelParam    = nullptr;
        std::atomic<float>* swingParam    = nullptr;
        std::atomic<float>* lengthParam   = nullptr;
        std::atomic<float>* resoParam     = nullptr;
        std::atomic<float>* playParam     = nullptr;
        std::atomic<float>* rvbDecayParam = nullptr;
        std::atomic<float>* dlyTimeParam  = nullptr;
        std::atomic<float>* dlyFbParam    = nullptr;
        std::atomic<float>* songParam     = nullptr;
        std::atomic<float>* recordParam   = nullptr;
        std::atomic<float>* recordQuantParam = nullptr;
    };
}
