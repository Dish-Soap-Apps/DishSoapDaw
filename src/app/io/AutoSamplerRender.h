#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include <vector>
#include "AutoSampler.h"
#include "OfflineRender.h"

namespace dishsoap::autosampler
{
    struct CapturedZone
    {
        Zone mapping;
        juce::AudioBuffer<float> audio;
    };

    // One progress window owns the entire key/velocity sweep. The caller parks
    // the realtime callback and enables the selected track's direct pre-fader
    // export tap before runThread(), exactly as it does for stem/freeze jobs.
    class CaptureJob final : public juce::ThreadWithProgressWindow
    {
    public:
        CaptureJob (PlaybackEngine& playbackEngine, double renderRate, int renderBlockSize,
                    int sourceTrackIndex, Settings captureSettings,
                    std::vector<std::shared_ptr<juce::AudioPluginInstance>> processorsToReset,
                    int channelLatencySamples, double captureStartSeconds)
            : ThreadWithProgressWindow ("Auto-sampling instrument...", true, true),
              engine (playbackEngine), sampleRate (renderRate), blockSize (renderBlockSize),
              trackIndex (sourceTrackIndex), settings (captureSettings),
              plan (makePlan (settings)), processors (std::move (processorsToReset)),
              latencySamples (juce::jmax (0, channelLatencySamples)),
              startSeconds (juce::jmax (0.0, captureStartSeconds))
        {}

        void run() override
        {
            try
            {
                captures.clear();
                captures.reserve (plan.size());
                const auto holdSamples = (juce::int64) std::llround (
                    settings.holdSeconds * sampleRate);
                const auto startSample = (juce::int64) std::llround (startSeconds * sampleRate);
                const int wantedSamples = juce::jmax (1, juce::roundToInt (
                    (settings.holdSeconds + settings.releaseSeconds) * sampleRate));
                const double renderSeconds = (wantedSamples + latencySamples) / sampleRate;

                for (size_t index = 0; index < plan.size() && ! threadShouldExit(); ++index)
                {
                    const auto& zone = plan[index];
                    setStatusMessage (juce::MidiMessage::getMidiNoteName (
                        zone.rootNote, true, true, 3)
                        + "  |  velocity " + juce::String (zone.triggerVelocity)
                        + "  |  " + juce::String ((int) index + 1)
                        + " of " + juce::String ((int) plan.size()));

                    // Each zone begins from a clean instrument/effect state;
                    // otherwise a previous note's voice or delay tail can leak
                    // into the next embedded sample.
                    for (const auto& processor : processors)
                        if (processor != nullptr)
                            processor->reset();

                    engine.setOfflineMidiProbe (
                        trackIndex, zone.rootNote, (float) zone.triggerVelocity / 127.0f,
                        startSample, startSample + holdSamples);
                    auto rendered = renderProject (
                        engine, sampleRate, blockSize, renderSeconds, false,
                        [this, index] (double progress)
                        {
                            setProgress (((double) index + progress)
                                         / juce::jmax (1.0, (double) plan.size()));
                            return ! threadShouldExit();
                        }, startSeconds);
                    if (threadShouldExit())
                        break;
                    if (engine.didOfflinePluginFail())
                    {
                        failure = "An isolated plugin stopped responding during capture.";
                        break;
                    }

                    const int first = juce::jlimit (0, juce::jmax (0, rendered.getNumSamples() - 1),
                                                    latencySamples);
                    const int available = juce::jmax (1, rendered.getNumSamples() - first);
                    const int count = juce::jmin (wantedSamples, available);
                    CapturedZone captured;
                    captured.mapping = zone;
                    captured.audio.setSize (2, count);
                    for (int channel = 0; channel < 2; ++channel)
                        captured.audio.copyFrom (channel, 0, rendered,
                                                 juce::jmin (channel, rendered.getNumChannels() - 1),
                                                 first, count);

                    if (settings.normalizeZones)
                    {
                        const float peak = juce::Decibels::decibelsToGain (
                            (float) truePeakDb (captured.audio));
                        if (peak > 0.0001f)
                            captured.audio.applyGain (
                                juce::Decibels::decibelsToGain (-1.0f) / peak);
                    }
                    captures.push_back (std::move (captured));
                }
            }
            catch (const std::exception& error)
            {
                failure = error.what();
            }
            catch (...)
            {
                failure = "The capture ran out of memory or a plugin stopped responding.";
            }
            engine.clearOfflineMidiProbe();
        }

        const std::vector<CapturedZone>& getCaptures() const noexcept { return captures; }
        const juce::String& getFailure() const noexcept { return failure; }
        bool completed() const noexcept
        {
            return failure.isEmpty() && captures.size() == plan.size();
        }

    private:
        PlaybackEngine& engine;
        double sampleRate;
        int blockSize;
        int trackIndex;
        Settings settings;
        std::vector<Zone> plan;
        std::vector<std::shared_ptr<juce::AudioPluginInstance>> processors;
        int latencySamples = 0;
        double startSeconds = 0.0;
        std::vector<CapturedZone> captures;
        juce::String failure;
    };
}
