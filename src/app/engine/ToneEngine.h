#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace dishsoap
{
    // A tiny sine-tone generator — our Phase 0 "hello audio".
    //
    // It is also the first place we obey the real-time audio rules (docs/ARCHITECTURE.md):
    // process() runs on the audio thread, so it does NO allocation, locking, or
    // I/O. The UI talks to it only through std::atomic values, and the gain is
    // ramped with juce::SmoothedValue so toggling the tone never clicks.
    class ToneEngine
    {
    public:
        // Called on the audio thread before playback starts (message thread is
        // blocked meanwhile), so it's safe to size things here.
        void prepare (double sampleRate);

        // Audio thread. Fills `buffer` with the tone (or silence) in place.
        void process (juce::AudioBuffer<float>& buffer, float monitorGain = 1.0f);

        // ── Controls — all callable from the message (UI) thread ──────────────
        void setEnabled (bool shouldBeOn) noexcept   { enabled.store (shouldBeOn); }
        void setGainDb  (float dB)        noexcept   { targetGainDb.store (dB); }
        void setFrequencyHz (float hz)    noexcept   { frequencyHz.store (hz); }

        bool isEnabled() const noexcept              { return enabled.load(); }

    private:
        std::atomic<bool>  enabled      { false };
        std::atomic<float> targetGainDb { -18.0f }; // gentle default level
        std::atomic<float> frequencyHz  { 220.0f }; // A3 — easy on the ears

        double sampleRate = 44100.0;
        double phase      = 0.0;                     // 0..2pi sine phase
        juce::SmoothedValue<float> gain;             // linear, click-free ramp
    };
}
