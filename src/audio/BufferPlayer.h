#pragma once

#include "core/LinuxRealtime.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include "dsp/SampleRateConversion.h"
#include "../app/engine/RealtimeStateExchange.h"
#include <atomic>
#include <memory>
#include <utility>

namespace dishsoap
{
    // UI publishes immutable audio/range/filter snapshots. The callback only
    // acquires a pointer and renders; retired buffers/tables are deleted by the
    // UI, never the audio thread. No AudioSourcePlayer lock surrounds this path.
    class BufferPlayer : private juce::AudioIODeviceCallback
    {
    public:
        explicit BufferPlayer (bool enableAudioOutput = true)
        {
            if (enableAudioOutput)
            {
                deviceManager = std::make_unique<juce::AudioDeviceManager>();
                deviceManager->initialiseWithDefaultDevices (0, 2);
                deviceManager->addAudioCallback (this);
            }
        }

        ~BufferPlayer() override
        {
            if (deviceManager != nullptr) deviceManager->removeAudioCallback (this);
            // exchange destruction follows only after all callbacks have stopped.
        }

        // Message thread. End is independent of loop; [start, end) is always
        // enforced. Failed/empty requests stop instead of replaying old audio.
        bool play (std::shared_ptr<const juce::AudioBuffer<float>> snapshot,
                   double fileRate, double from01, double end01 = 1.0, bool loop = false)
        {
            stop();
            const auto outputRate = deviceRate.load();
            if (snapshot == nullptr || snapshot->getNumChannels() <= 0 || snapshot->getNumSamples() <= 0
                || ! dsp::BandlimitedResampler::validRate (fileRate)
                || ! dsp::BandlimitedResampler::validRate (outputRate)
                || ! std::isfinite (from01) || ! std::isfinite (end01))
                return false;
            const int n = snapshot->getNumSamples();
            const int first = (int) std::llround (juce::jlimit (0.0, 1.0, from01) * n);
            const int end = (int) std::llround (juce::jlimit (0.0, 1.0, end01) * n);
            if (first >= end) return false;
            auto next = std::make_unique<Snapshot> (std::move (snapshot), fileRate, outputRate);
            next->first = first;
            next->end = end;
            next->loop = loop;
            next->generation = ++nextGeneration;
            requested.store (next->generation);
            exchange.publish (std::move (next));
            return true;
        }

        void stop() noexcept { requested.store (0); }
        bool isPlaying() const noexcept
        {
            const auto request = requested.load();
            return request != 0 && request != finished.load();
        }

        double playhead01() const noexcept
        {
            const auto request = requested.load();
            if (request == 0 || request == finished.load() || request != positionGeneration.load()) return -1.0;
            return positionShared.load();
        }

        void collectGarbage() { exchange.collectGarbage(); } // message thread

        // The same production device/render entry points are usable offline,
        // without creating an audio device, native window or private-access shim.
        void prepareForDevice (double rate) noexcept { deviceRate.store (rate); }
        void render (juce::AudioBuffer<float>& output, int first, int count) noexcept
        {
            first = juce::jlimit (0, output.getNumSamples(), first);
            count = juce::jlimit (0, output.getNumSamples() - first, count);
            renderBlock (output.getArrayOfWritePointers(), output.getNumChannels(), first, count);
        }

    private:
        static_assert (std::atomic<double>::is_always_lock_free
                       && std::atomic<juce::uint64>::is_always_lock_free,
                       "Preview position/transport atomics must not use callback locks");
        struct Snapshot
        {
            Snapshot (std::shared_ptr<const juce::AudioBuffer<float>> audioToUse, double sourceRate,
                      double outputRateToUse)
                : audio (std::move (audioToUse)), converter (sourceRate, outputRateToUse),
                  outputRate (outputRateToUse) {}
            const std::shared_ptr<const juce::AudioBuffer<float>> audio;
            const dsp::BandlimitedResampler converter;
            const double outputRate;
            juce::uint64 generation = 0;
            int first = 0, end = 0;
            bool loop = false;
        };

        void renderBlock (float* const* output, int channels, int start, int count) noexcept
        {
            for (int ch = 0; ch < channels; ++ch)
                if (output[ch] != nullptr) juce::FloatVectorOperations::clear (output[ch] + start, count);
            const auto* state = exchange.acquire();
            if (state == nullptr || state->generation != requested.load()
                || state->generation == finished.load()) return;
            if (! juce::exactlyEqual (state->outputRate, deviceRate.load()))
            {
                // Device-rate changes invalidate the prebuilt filter. Stop;
                // the next Play builds for the new rate off the callback.
                finished.store (state->generation);
                return;
            }
            if (activeGeneration != state->generation)
            {
                activeGeneration = state->generation;
                frame = 0;
            }
            const auto& audio = *state->audio;
            const double span = state->end - state->first;
            for (int i = 0; i < count; ++i)
            {
                double local = (double) frame * state->converter.ratio();
                if (state->loop) local = std::fmod (local, span);
                else if (local >= span) { finished.store (state->generation); break; }
                const double position = state->first + local;
                for (int ch = 0; ch < channels; ++ch)
                    if (output[ch] != nullptr)
                    {
                        const float value = state->converter.read (
                            audio.getReadPointer (juce::jmin (ch, audio.getNumChannels() - 1)),
                            position, state->first, state->end, state->loop);
                        output[ch][start + i] = std::isfinite (value) ? value : 0.0f;
                    }
                ++frame;
            }
            double nextPosition = (double) frame * state->converter.ratio();
            if (state->loop) nextPosition = std::fmod (nextPosition, span);
            else if (nextPosition >= span) finished.store (state->generation);
            positionShared.store (juce::jlimit (0.0, 1.0,
                (state->first + nextPosition) / audio.getNumSamples()));
            positionGeneration.store (state->generation);
        }

        void audioDeviceIOCallbackWithContext (const float* const*, int,
            float* const* output, int channels, int samples,
            const juce::AudioIODeviceCallbackContext&) override
        {
            realtime::noteDeviceThread();   // so the message thread can ask for realtime scheduling
            renderBlock (output, channels, 0, samples);
        }
        void audioDeviceAboutToStart (juce::AudioIODevice* device) override
        {
            prepareForDevice (device->getCurrentSampleRate());
        }
        void audioDeviceStopped() override { stop(); prepareForDevice (0.0); }

        std::unique_ptr<juce::AudioDeviceManager> deviceManager;
        RealtimeStateExchange<Snapshot> exchange;
        std::atomic<double> deviceRate { 44100.0 }, positionShared { 0.0 };
        std::atomic<juce::uint64> requested { 0 }, finished { 0 }, positionGeneration { 0 };
        juce::uint64 nextGeneration = 0; // UI only
        juce::uint64 activeGeneration = 0, frame = 0; // audio only

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BufferPlayer)
    };
}
