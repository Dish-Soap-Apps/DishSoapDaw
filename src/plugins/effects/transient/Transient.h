#pragma once

#include "core/PluginBase.h"
#include "dsp/EnvelopeFollower.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Transient shaper: boosts or softens attacks and sustains independently.
    // A fast and a slow envelope follower bracket the signal — when the fast one
    // leads the slow one we're in an attack; when it trails, a sustain. Apply
    // separate gain to each.
    //
    // Pro touches: Sensitivity (how aggressively attack/sustain are separated),
    // a smoothed gain envelope (no zipper distortion), parallel Mix and Output.
    // Publishes dry/wet envelopes + the applied gain so the editor can show the
    // punch being added or removed.
    class TransientProcessor : public PluginBase
    {
    public:
        TransientProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // --- scope (audio thread -> UI; relaxed atomics, benign races) ---
        static constexpr int scopeN = 256;
        std::array<std::atomic<float>, scopeN> envInHist {};   // dry peak envelope (linear)
        std::array<std::atomic<float>, scopeN> envOutHist {};  // processed peak envelope (linear)
        std::array<std::atomic<float>, scopeN> gainHist {};    // shaping gain as heard, after Mix, before Output (dB, signed)
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiGainDb { 0.0f };                  // latest of the same (dB, +boost/-cut)

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        dsp::EnvelopeFollower fast, slow;      // stereo-linked detectors
        float gainCoef = 0.0f, gainSmoothed = 1.0f;

        // Hop accumulation for the scrolling graph.
        int   hopSize = 256, hopCounter = 0;
        float hopEnvIn = 0.0f, hopEnvOut = 0.0f, hopGainDb = 0.0f;

        std::atomic<float>* attackParam  = nullptr;   // dB applied to attacks
        std::atomic<float>* sustainParam = nullptr;   // dB applied to sustains
        std::atomic<float>* sensParam    = nullptr;   // detection contrast
        std::atomic<float>* outputParam  = nullptr;   // dB makeup
        std::atomic<float>* mixParam     = nullptr;   // dry/wet
    };
}
