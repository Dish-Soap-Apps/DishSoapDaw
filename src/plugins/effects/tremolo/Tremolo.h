#pragma once

#include "core/PluginBase.h"
#include "dsp/Lfo.h"
#include <atomic>

namespace dishsoap
{
    // Tremolo / auto-pan: an LFO modulates either the amplitude (tremolo) or the
    // stereo position (auto-pan, constant-power). Pro touches: tempo Sync (note
    // divisions locked to the host BPM), anti-click Smoothing (rounds square/saw
    // edges so choppy shapes don't click), and a stereo Phase offset so the L/R
    // tremolo can move out of phase (harmonic / stereo tremolo).
    //
    // Publishes the LFO phase + current rate so the editor can animate the shape.
    class TremoloProcessor : public PluginBase
    {
    public:
        TremoloProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        static float beatsForDivision (int idx) noexcept    // beats per LFO cycle
        { static const float b[10] = { 4.0f, 2.0f, 1.5f, 1.0f, 2.0f / 3.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f };
          return b[juce::jlimit (0, 9, idx)]; }

        std::atomic<float> uiLfoPhase { 0.0f };
        std::atomic<float> uiRateHz   { 5.0f };
        std::atomic<float> uiGainL    { 1.0f };    // the gain last applied to the left channel
        std::atomic<float> uiGainR    { 1.0f };    // and to the right

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        double lfoPhase = 0.0;
        float  modSm[2] { 0.0f, 0.0f };     // smoothed modulation per channel

        std::atomic<float>* modeParam     = nullptr;   // 0 = tremolo, 1 = auto-pan
        std::atomic<float>* rateParam     = nullptr;   // Hz (free mode)
        std::atomic<float>* syncParam     = nullptr;   // tempo sync on/off
        std::atomic<float>* divisionParam = nullptr;   // note division (sync mode)
        std::atomic<float>* depthParam    = nullptr;
        std::atomic<float>* shapeParam    = nullptr;
        std::atomic<float>* smoothParam   = nullptr;   // anti-click
        std::atomic<float>* phaseParam    = nullptr;   // stereo phase offset (cycles)
    };
}
