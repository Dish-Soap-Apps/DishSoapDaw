#pragma once

#include "core/PluginBase.h"
#include "core/SampleIO.h"
#include "dsp/SampleVoice.h"
#include "dsp/Reverb.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/AntialiasedNonlinearity.h"
#include <array>
#include <vector>

namespace dishsoap
{
    static constexpr int kMaxDrumPadLayers = 8;

    struct DrumPadLayer
    {
        std::shared_ptr<const juce::AudioBuffer<float>> sample;
        double sampleRate = 44100.0;
        juce::String name { "-" };
        int velocityLow = 1;
        int velocityHigh = 127;
    };

    // One drum pad: a sample stack plus its per-pad edit settings. Pads play as
    // one-shots (note-off is ignored); a choke group lets pads cut each other
    // (e.g. open vs closed hat). Stored in the plugin state, not the APVTS.
    struct DrumPad
    {
        std::vector<DrumPadLayer> layers;
        juce::String name { "-" };
        int layerMode = 0;       // 0 single, 1 velocity, 2 round robin, 3 velocity + RR
        juce::uint32 rrIndex = 0; // audio-thread runtime state; intentionally not persisted
        int   note = 36;
        float gainDb = 0.0f;
        float pan = 0.0f;         // -1..1
        float tune = 0.0f;        // semitones
        float attack = 0.001f;
        float decay = 4.0f;       // also the pad "length" (sustain is 0)
        bool  hold = false;       // play the whole sample at full level; Decay is ignored
        float start01 = 0.0f, end01 = 1.0f;
        bool  reverse = false;
        int   chokeGroup = 0;     // 0 = none
        bool  muted = false, soloed = false;
        float velSens = 1.0f;     // 0..1: how much velocity drives level
        int   filterType = 0;     // 0 off, 1 LP, 2 HP, 3 BP
        float cutoff = 20000.0f;  // Hz
        float reso = 0.0f;        // 0..1
        float drive = 0.0f;       // allocation-free per-pad saturation insert
        float revSend = 0.0f;     // post-insert send to shared reverb
        float delSend = 0.0f;     // post-insert send to shared stereo delay
        int   outputBus = 0;      // 0 = main, 1..15 = auxiliary stereo output

        bool hasSample() const noexcept { return ! layers.empty() && layers.front().sample != nullptr; }

        int pickLayer (float velocity01) noexcept
        {
            const int count = juce::jmin ((int) layers.size(), kMaxDrumPadLayers);
            if (count <= 1 || layerMode == 0)
                return count > 0 ? 0 : -1;

            if (layerMode == 2)
            {
                const int result = (int) (rrIndex % (juce::uint32) count);
                ++rrIndex;
                return result;
            }

            const int velocity = juce::jlimit (1, 127, juce::roundToInt (velocity01 * 127.0f));
            std::array<int, kMaxDrumPadLayers> matches {};
            int numMatches = 0;
            int nearest = 0, nearestDistance = 128;
            for (int i = 0; i < count; ++i)
            {
                const auto& layer = layers[(size_t) i];
                const int lo = juce::jlimit (1, 127, layer.velocityLow);
                const int hi = juce::jlimit (lo, 127, layer.velocityHigh);
                const int distance = velocity < lo ? lo - velocity : velocity > hi ? velocity - hi : 0;
                if (distance < nearestDistance)
                {
                    nearest = i;
                    nearestDistance = distance;
                }
                if (distance == 0)
                    matches[(size_t) numMatches++] = i;
            }

            if (numMatches == 0)
                return nearest; // malformed/gapped maps still make sound
            if (layerMode == 1 || numMatches == 1)
                return matches[0];

            const int result = matches[(size_t) (rrIndex % (juce::uint32) numMatches)];
            ++rrIndex;
            return result;
        }
    };

    static constexpr int kNumPads = 16;

    class DrumMachineProcessor : public PluginBase,
                                 public juce::ChangeBroadcaster
    {
    public:
        DrumMachineProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;

        // ── Editor access (message thread) ────────────────────────────────────
        DrumPad& pad (int i)                 { return pads[(size_t) i]; }
        void loadPadSample (int padIndex, const juce::File&);
        void addPadLayer (int padIndex, const juce::File&);
        void removePadLayer (int padIndex, int layerIndex);
        void rebalancePadVelocityLayers (int padIndex);
        void triggerPad (int padIndex, float velocity);   // audition from the editor
        void notifyPadEdited()
        {
            // Per-pad controls live in the plugin's extra state rather than its
            // small global APVTS. Notify the host once at gesture end so it can
            // checkpoint/dirty that non-parameter state without a drag storm.
            updateHostDisplay();
            sendChangeMessage();
        }

        // Pad-trigger pulse for the editor's flash (audio thread → UI).
        float consumeFlash (int i) noexcept { return padFlash[(size_t) i].exchange (0.0f, std::memory_order_relaxed); }
        // The loudest a pad's own output (after its filter and drive, before
        // the kit level) has been since the editor last asked, as a gain.
        float consumePadPeak (int i) noexcept { return padPeak[(size_t) i].exchange (0.0f, std::memory_order_relaxed); }
        bool  anySolo() const noexcept { for (auto& p : pads) if (p.soloed) return true; return false; }

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioFormatManager formats;

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void processChunk (juce::AudioBuffer<float>& chunk, const juce::MidiBuffer& midi,
                           int chunkStart, int totalSamples);
        void startPad (int padIndex, float velocity, int sampleOffset);
        void renderVoices (juce::AudioBuffer<float>&, int start, int num);
        juce::String capturePadPresetState (bool includeSamples = false) const;
        void applyFactoryPresetExtraState (const juce::String&) override;

        struct VoiceSlot
        {
            dsp::SampleVoice voice;
            std::shared_ptr<const juce::AudioBuffer<float>> held;
            int chokeGroup = 0;
            int padIndex = 0;
            juce::uint32 age = 0;
            bool active = false;
        };

        std::array<DrumPad, kNumPads> pads;
        std::array<VoiceSlot, kNumPads> voices;
        std::array<juce::AudioBuffer<float>, kNumPads> padBuffers;
        std::vector<std::uint8_t> panicSamples;
        std::array<std::array<dsp::AntialiasedTanh, 2>, kNumPads> padSaturation;
        juce::AudioBuffer<float> reverbBus, delayBus;
        dsp::Reverb sendReverb;
        std::array<dsp::DelayLine, 2> sendDelay;
        std::array<dsp::Biquad, 2> sendDelayTone;
        std::array<std::atomic<float>, kNumPads> padFlash {};
        std::array<std::atomic<float>, kNumPads> padPeak {};   // for the editor's signal-path read-out only
        struct UiTrigger { int pad = 0; float velocity = 0.8f; };
        std::array<UiTrigger, 64> uiTriggerQueue {};
        std::atomic<unsigned int> uiTriggerWrite { 0 }, uiTriggerRead { 0 };
        int preparedBlockSize = 0;
        juce::uint32 ageCounter = 0;
        std::atomic<float>* levelParam = nullptr;
        std::atomic<float>* reverbDecayParam = nullptr;
        std::atomic<float>* delayTimeParam = nullptr;
        std::atomic<float>* delayFeedbackParam = nullptr;
        double hostRate = 44100.0;
    };
}
