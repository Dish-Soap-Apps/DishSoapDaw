#pragma once

#include "core/PluginBase.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // A MIDI-effect arpeggiator: it consumes the held chord on its input and
    // emits a timed one-note-at-a-time pattern on its output, which the host
    // feeds into the track's instrument (see PlaybackEngine staged hosting).
    //
    // Real-time safe: processBlock does no allocation, locks or I/O — held notes
    // live in a fixed 128-slot table and the pattern in fixed arrays. Tempo
    // comes from the host play-head when present, else a 120 BPM fallback.
    // While the host transport plays, steps follow the song position's grid;
    // stopped, they run free from the first note.
    class ArpeggiatorProcessor : public PluginBase
    {
    public:
        ArpeggiatorProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // --- pattern snapshot for the editor (audio thread → UI) ---
        static constexpr int uiMax = 32;
        std::array<std::atomic<int>, uiMax> uiPattern {};   // note numbers, padded
        std::atomic<int> uiPatternLen { 0 };
        std::atomic<int> uiStep { 0 };
        std::atomic<int> uiEditStep { 0 };
        std::atomic<int> uiVoices { 1 };
        std::atomic<int> uiLow { 60 }, uiHigh { 72 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        void rebuildPattern (int octaves, int mode);

        std::atomic<float>* rateParam = nullptr;
        std::atomic<float>* modeParam = nullptr;   // 0 up · 1 down · 2 up-down · 3 down-up · 4 as-played · 5 random
        std::atomic<float>* octParam  = nullptr;   // 1..4
        std::atomic<float>* gateParam = nullptr;   // 0.05..1 of a step
        std::atomic<float>* swingParam = nullptr;  // 0..0.75
        std::atomic<float>* velParam  = nullptr;   // 0..1 scales output velocity
        std::atomic<float>* holdParam = nullptr;   // latch held notes after release
        std::atomic<float>* estepsParam  = nullptr;  // euclidean cycle length; 1 = off
        std::atomic<float>* epulsesParam = nullptr;  // hits per cycle
        std::atomic<float>* ratchetParam = nullptr;  // 1..4 retriggers per step
        std::atomic<float>* stepEditParam = nullptr; // enable the programmable lane
        std::atomic<float>* stepLengthParam = nullptr;
        std::atomic<float>* chordParam = nullptr;    // 1..4 notes per trigger
        std::atomic<float>* strumParam = nullptr;    // signed milliseconds
        static constexpr int editSteps = 16;
        std::array<std::atomic<float>*, editSteps> stepOnParam {};
        std::array<std::atomic<float>*, editSteps> stepPitchParam {};
        std::array<std::atomic<float>*, editSteps> stepVelocityParam {};
        std::array<std::atomic<float>*, editSteps> stepGateParam {};

        // Euclidean gate. The app has a tested version of this rule in
        // MusicMath.h, but that one returns a vector - which cannot be built on
        // the audio thread. Same closed-form test, one step at a time, no
        // allocation: slot i is a hit when the running pulse count ticks over.
        static bool euclidHit (int index, int steps, int pulses) noexcept
        {
            if (steps <= 1 || pulses >= steps) return true;
            if (pulses <= 0)                   return false;
            const int i = ((index % steps) + steps) % steps;
            if (i == 0) return true;
            return (i * pulses) / steps != ((i - 1) * pulses) / steps;
        }
        int euclidIndex = 0;

        // Ratchet state: how many retriggers of the CURRENT step are still to
        // come, and how long each one lasts.
        int    ratchetLeft = 0;
        double ratchetDur  = 0.0;
        int    editStepIndex = -1;

        double hostRate = 44100.0;

        std::array<juce::uint8, 128> heldVel {};   // notes the arp plays (held or latched)
        std::array<bool, 128> keysDown {};         // notes physically held right now
        int keysDownCount = 0;
        bool holdWasOn = false;
        std::array<int, 128> orderList {};         // notes in press order (for As-Played)
        int orderLen = 0;
        void addOrder (int note)    { if (orderLen < 128) orderList[(size_t) orderLen++] = note; }
        void removeOrder (int note)
        {
            for (int i = 0; i < orderLen; ++i)
                if (orderList[(size_t) i] == note)
                { for (int j = i; j < orderLen - 1; ++j) orderList[(size_t) j] = orderList[(size_t) (j + 1)]; --orderLen; return; }
        }

        std::array<int, 512>         pattern {};
        std::array<juce::uint8, 512> patternVel {};
        int  patternLen = 0;
        bool randomMode = false;
        int  stepIndex  = 0;

        double samplesPerStep = 22050.0;
        double stepCountdown  = 0.0;
        struct Voice
        {
            int note = -1;
            juce::uint8 velocity = 1;
            double onCountdown = -1.0;
            double offCountdown = -1.0;
            bool sounding = false;
        };
        std::array<Voice, 4> voices {};
        juce::MidiBuffer passthrough;
        bool   longStep = true;          // swing parity

        // While the host transport plays, steps sit on the division's grid
        // counted from beat 0. These are song positions in beats: the next
        // step or ratchet boundary, where the current step ends, and the
        // length of one ratchet of it.
        bool   songLocked = false;
        double expectedPpq = 0.0;        // where the song should be next block
        double nextBoundaryPpq = 0.0;
        double stepEndPpq = 0.0;
        double ratchetBeats = 0.0;

        juce::uint32 rngState = 0x2545F491u;
        juce::uint32 nextRandom() noexcept
        {
            rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
            return rngState;
        }
    };
}
