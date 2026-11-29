#pragma once

#include "core/PluginBase.h"
#include "core/ExsImport.h"
#include "core/SampleIO.h"
#include "core/SfzImport.h"
#include "dsp/SampleVoice.h"
#include "dsp/SampleZoneMap.h"
#include "dsp/VoiceExpression.h"
#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
    class SamplerProcessor;

    // One keyboard-mapped voice: wraps a dsp::SampleVoice and holds a
    // shared_ptr to the loaded sample so it survives a reload mid-note.
    class SamplerVoice : public juce::SynthesiserVoice
    {
    public:
        SamplerVoice (SamplerProcessor& ownerToUse,
                      const dsp::ExpressiveSynthesiser& expressionSourceToUse)
            : owner (ownerToUse), expressionSource (expressionSourceToUse) {}

        bool canPlaySound (juce::SynthesiserSound*) override { return true; }
        void setCurrentPlaybackSampleRate (double sr) override
        {
            juce::SynthesiserVoice::setCurrentPlaybackSampleRate (sr);
            if (sr > 0.0) voice.setOutputRate (sr);
        }

        void startNote (int midiNote, float velocity, juce::SynthesiserSound*, int) override;
        void stopNote (float, bool allowTailOff) override
        {
            voice.stop (allowTailOff);
            if (! allowTailOff) clearCurrentNote();
        }
        void pitchWheelMoved (int v) override
        { expression.pitchWheelMoved (v); }
        void controllerMoved (int controller, int value) override
        { expression.controllerMoved (controller, value); }
        void aftertouchChanged (int value) override
        { expression.aftertouchChanged (value); }
        void channelPressureChanged (int value) override
        { expression.channelPressureChanged (value); }

        void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override;

    private:
        SamplerProcessor& owner;
        const dsp::ExpressiveSynthesiser& expressionSource;
        dsp::VoiceExpressionState expression;
        dsp::SampleVoice voice;
        std::shared_ptr<const juce::AudioBuffer<float>> held;   // keeps audio alive
    };

    struct SamplerSound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override    { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    struct SamplerZone
    {
        dsp::SampleZoneSpec mapping;
        std::shared_ptr<const juce::AudioBuffer<float>> sample;
        double sampleRate = 44100.0;
        juce::String name { "(no sample)" };
        bool useGlobalRoot = false;   // legacy one-sample mode follows the Root parameter
        bool usePlaybackOverride = false;
        bool pitchTracking = true, oneShot = false, reverse = false, loop = false, pingpong = false;
        bool loopUntilRelease = false;
        double playStart01 = 0.0, playEnd01 = 1.0, loopStart01 = 0.0, loopEnd01 = 1.0;
        float loopXfade01 = 0.0f, pan = 0.0f;
    };

    struct SamplerZoneImportResult
    {
        int imported = 0;
        int missingFiles = 0;
        int invalidRegions = 0;
        juce::String message;

        bool succeeded() const noexcept { return imported > 0; }
    };

    class SamplerProcessor : public PluginBase,
                             public juce::ChangeBroadcaster   // notifies editor on load
    {
    public:
        explicit SamplerProcessor (juce::String name = "Dish Soap Sampler",
                                   Kind kind = Kind::synth);

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        // Sample audio lives outside the APVTS, so override state to include it.
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;

        // ── Sample management (message thread) ────────────────────────────────
        // Replace the instrument with one legacy full-range sample.
        void loadSampleFile (const juce::File&);
        void replaceWithAudio (LoadedAudio loaded) { setSingleSample (std::move (loaded)); }
        // Add one zone, or import several files and map them across the keyboard
        // by root notes inferred from names (C3, F#4, ...).
        void addZoneFile (const juce::File&);
        void addZoneFiles (const juce::Array<juce::File>&);
        SamplerZoneImportResult importSfzFile (const juce::File&);
        SamplerZoneImportResult importExsFile (const juce::File&);
        void removeZone (int index);
        void updateZoneMapping (int index, dsp::SampleZoneSpec);

        int getNumZones() const noexcept;
        SamplerZone getZone (int index) const;
        juce::String getSampleName() const;

        // For the editor waveform.
        std::shared_ptr<const juce::AudioBuffer<float>> getSample (int zone = 0) const;

        // Per-trigger settings, refreshed from the APVTS each block.
        dsp::SampleSettings currentSettings;
        bool prepareVoice (int midiNote, float velocity,
                           std::shared_ptr<const juce::AudioBuffer<float>>& heldSample,
                           double& sourceRate, dsp::SampleSettings& settings) noexcept;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioFormatManager formats;

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullSettings();
        void setSingleSample (LoadedAudio);
        void publishZones (std::shared_ptr<std::vector<SamplerZone>>);
        static int inferRootNote (const juce::String& filename);

        dsp::ExpressiveSynthesiser synth;
        std::shared_ptr<const std::vector<SamplerZone>> currentZones {
            std::make_shared<const std::vector<SamplerZone>>() };
        std::vector<std::shared_ptr<const std::vector<SamplerZone>>> retiredZoneSnapshots;
        std::atomic<const std::vector<SamplerZone>*> activeZones { nullptr };
        std::atomic<juce::uint32> zoneReaders { 0 };
        std::array<std::atomic<juce::uint32>, 17> roundRobinCounters {};
    };
}
