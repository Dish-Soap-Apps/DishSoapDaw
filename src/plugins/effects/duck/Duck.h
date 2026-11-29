#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    class DuckProcessor final : public PluginBase
    {
    public:
        static constexpr int maxSteps = 16;
        static constexpr int scopeSize = 256;
        enum class Mode { external, automatic, pattern };

        DuckProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void reset() override;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        bool isBusesLayoutSupported (const BusesLayout&) const override;

        static juce::StringArray divisions();
        static double beatsPerStep (int index) noexcept;
        // Raised-cosine ramps have zero slope at their endpoints. If the requested
        // shape is longer than a step, fit the whole shape rather than hard-cut it.
        static float rhythmicEnvelope (double elapsedSeconds, double stepSeconds,
                                       double attackMs, double holdMs, double releaseMs) noexcept;
        std::atomic<float> uiReductionDb { 0.0f }, uiKeyDb { -100.0f }, uiOutputDb { -100.0f };
        std::atomic<double> uiTempo { 120.0 };
        std::atomic<int> uiStep { -1 };
        std::atomic<bool> uiKeyConnected { false }, uiHostClock { false }, uiRunning { false };
        std::array<std::atomic<float>, scopeSize> scope {};
        std::atomic<int> scopeWrite { 0 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void process (juce::AudioBuffer<float>&, bool hostBypass);
        enum Param { mode, detector, clock, division, steps, tempo, depth, attack, hold,
                     release, threshold, ratio, knee, highpass, mix, output, bypass, numParams };
        static constexpr std::array<const char*, numParams> parameterIds {
            "mode", "detector", "clock", "division", "steps", "tempo", "depth", "attack",
            "hold", "release", "threshold", "ratio", "knee", "highpass", "mix", "output", "bypass"
        };
        float value (Param p) const noexcept;
        std::array<std::atomic<float>*, numParams> params {};
        std::array<std::atomic<float>*, maxSteps> stepParams {};
        std::array<dsp::Biquad, 2> keyFilters;
        double sr = 48000.0, freeBeats = 0.0;
        float detectorPeak = 0.0f, heldReduction = 0.0f, externalReduction = 0.0f;
        float smoothedReduction = 0.0f, lastHighpass = -1.0f;
        int holdRemaining = 0, scopeCounter = 0, scopeHop = 48;
        float scopePeak = 0.0f;
        juce::SmoothedValue<float> wet, outputGain, enabled;
    };
}
