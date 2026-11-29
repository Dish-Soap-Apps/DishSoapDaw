#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>   // JUCE_ASSERT_MESSAGE_THREAD
#include <vector>
#include <functional>

namespace dishsoap
{
    // Streams a recording take to a WAV file. MESSAGE THREAD ONLY — the audio
    // thread fills the engine's lock-free ring; whoever owns this (the app's
    // UI timer) drains that ring into append(). Device sample rate; bit depth
    // is chosen by the caller (16 / 24 / 32-float).
    class TakeRecorder
    {
    public:
        struct RecordedPass
        {
            juce::int64 sourceOffsetSamples = 0;
            juce::int64 numSamples = 0;
            double timelineStartSeconds = 0.0;
        };

        // An injectable disk stream keeps write/seek failure tests portable.
        using OutputFactory = std::function<std::unique_ptr<juce::FileOutputStream> (const juce::File&)>;
        explicit TakeRecorder (OutputFactory factory = {}) : outputFactory (std::move (factory)) {}
        ~TakeRecorder() { finish(); }

        // Turns one uninterrupted recording file into source-offset loop
        // passes. Boundaries come from the audio callback, so the split stays
        // sample-accurate without rotating disk writers from the UI timer.
        // Invalid/duplicate boundaries are ignored and a non-loop recording
        // naturally produces one pass.
        static std::vector<RecordedPass> planLoopPasses (
            juce::int64 totalSamples,
            const std::vector<juce::int64>& boundarySamples,
            double firstTimelineStartSeconds,
            double repeatedTimelineStartSeconds)
        {
            std::vector<RecordedPass> passes;
            if (totalSamples <= 0)
                return passes;

            juce::int64 offset = 0;
            bool first = true;
            for (const auto boundary : boundarySamples)
            {
                if (boundary <= offset || boundary >= totalSamples)
                    continue;
                passes.push_back ({ offset, boundary - offset,
                                    first ? firstTimelineStartSeconds
                                          : repeatedTimelineStartSeconds });
                offset = boundary;
                first = false;
            }
            passes.push_back ({ offset, totalSamples - offset,
                                first ? firstTimelineStartSeconds
                                      : repeatedTimelineStartSeconds });
            return passes;
        }

        // MESSAGE THREAD. Extracts one track's snapshotted input route from the
        // engine's multi-channel drain block. `dest` is pre-sized when record
        // starts, so draining never reallocates during a take.
        static void copyInputRoute (const juce::AudioBuffer<float>& source,
                                    juce::AudioBuffer<float>& dest,
                                    int firstChannel, int numChannels,
                                    int numSamples)
        {
            const int width = numChannels == 1 ? 1 : 2;
            jassert (dest.getNumChannels() >= width);
            jassert (dest.getNumSamples() >= numSamples);

            for (int ch = 0; ch < width; ++ch)
            {
                const int sourceChannel = firstChannel + ch;
                if (sourceChannel >= 0 && sourceChannel < source.getNumChannels())
                    dest.copyFrom (ch, 0, source, sourceChannel, 0, numSamples);
                else
                    dest.clear (ch, 0, numSamples);
            }
        }

        // bitsPerSample: 16, 24, or 32 (32 = float, the archival choice - it
        // cannot clip on the way to disk, at the cost of file size).
        bool start (const juce::File& file, double sampleRate, int numChannels = 2,
                    int bitsPerSample = 24)
        {
            JUCE_ASSERT_MESSAGE_THREAD
            jassert (writer == nullptr);
            if (writer != nullptr) return false;
            failed = false;
            samplesWritten = 0;
            targetFile = file;
            // A take always gets a new path. Never erase an existing recording.
            if (file.exists() || ! file.getParentDirectory().createDirectory())
            {
                failed = true;
                return false;
            }
            // Blocks are already batched by the recording FIFO. Unbuffered
            // writes expose disk errors in this drain, without fsync per block.
            output = outputFactory ? outputFactory (file) : file.createOutputStream (0);
            if (output == nullptr || ! output->openedOk())
            {
                failed = true;
                output.reset();
                return false;
            }
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<ForwardingStream> (*this);

            juce::WavAudioFormat wav;
            writer = wav.createWriterFor (stream,   // writer takes the stream on success
                                          juce::AudioFormatWriterOptions()
                                              .withSampleRate (sampleRate)
                                              .withNumChannels (numChannels)
                                              .withBitsPerSample (bitsPerSample == 16 ? 16
                                                                  : bitsPerSample == 32 ? 32 : 24));
            if (writer == nullptr || failed || output->getStatus().failed())
            {
                failed = true;
                writer.reset();
                output.reset();
                return false;
            }
            return true;
        }

        bool append (const juce::AudioBuffer<float>& buffer, int numSamples)
        {
            if (writer == nullptr || failed) return false;
            if (numSamples > 0)
            {
                if (! writer->writeFromAudioSampleBuffer (buffer, 0, numSamples)
                    || output->getStatus().failed())
                    failed = true;
                if (! failed) samplesWritten += numSamples;
            }
            return ! failed;
        }

        // Flushes/closes but retains a failed partial file for recovery. Callers
        // must check hasError() AFTER finish(), which also detects header errors.
        juce::File finish()
        {
            writer.reset();   // destructor flushes the WAV header
            if (output != nullptr)
            {
                output->flush();
                failed = failed || output->getStatus().failed();
                output.reset();
            }
            auto file = targetFile;
            targetFile = juce::File();
            return file;
        }

        bool isActive() const                  { return writer != nullptr; }
        bool hasError() const                  { return failed; }
        juce::File getOutputFile() const       { return targetFile; }
        juce::int64 getSamplesWritten() const  { return samplesWritten; }

    private:
        struct ForwardingStream final : juce::OutputStream
        {
            explicit ForwardingStream (TakeRecorder& recorder) : owner (recorder) {}
            void flush() override
            {
                owner.output->flush();
                owner.failed = owner.failed || owner.output->getStatus().failed();
            }
            juce::int64 getPosition() override { return owner.output->getPosition(); }
            bool setPosition (juce::int64 position) override
            {
                const bool ok = owner.output->setPosition (position);
                owner.failed = owner.failed || ! ok || owner.output->getStatus().failed();
                return ok;
            }
            bool write (const void* data, size_t size) override
            {
                const bool ok = owner.output->write (data, size);
                owner.failed = owner.failed || ! ok || owner.output->getStatus().failed();
                return ok;
            }
            TakeRecorder& owner;
        };
        OutputFactory outputFactory;
        std::unique_ptr<juce::FileOutputStream> output; // outlives encoder/header finalization
        std::unique_ptr<juce::AudioFormatWriter> writer;
        bool failed = false;
        juce::File  targetFile;
        juce::int64 samplesWritten = 0;

        JUCE_DECLARE_NON_COPYABLE (TakeRecorder)
    };
}
