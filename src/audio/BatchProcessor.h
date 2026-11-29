#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <functional>
#include <set>
#include <vector>
#include "core/AudioEditOps.h"
#include "dsp/NoiseReduce.h"
#include "core/ExportFileTransaction.h"

namespace dishsoap
{
    enum class BatchOperation
    {
        normalize,
        gainUp3,
        gainDown3,
        removeDc,
        invertPhase,
        trimSilence,
        deClick,
        deClip,
        noiseGentle,
        noiseMedium,
        noiseStrong
    };

    inline juce::String batchOperationName (BatchOperation op)
    {
        switch (op)
        {
            case BatchOperation::normalize:    return "Normalize peak to -0.3 dB";
            case BatchOperation::gainUp3:      return "Gain +3 dB";
            case BatchOperation::gainDown3:    return "Gain -3 dB";
            case BatchOperation::removeDc:     return "Remove DC offset";
            case BatchOperation::invertPhase:  return "Invert phase";
            case BatchOperation::trimSilence:  return "Trim silence (-60 dB)";
            case BatchOperation::deClick:      return "De-click";
            case BatchOperation::deClip:       return "De-clip";
            case BatchOperation::noiseGentle:  return "Noise reduction - Gentle";
            case BatchOperation::noiseMedium:  return "Noise reduction - Medium";
            case BatchOperation::noiseStrong:  return "Noise reduction - Strong";
        }
        return "Unknown operation";
    }

    inline juce::AudioBuffer<float> applyBatchOperation (juce::AudioBuffer<float> buffer,
                                                          double sampleRate,
                                                          BatchOperation op)
    {
        switch (op)
        {
            case BatchOperation::normalize:
                audioedit::normalize (buffer);
                break;
            case BatchOperation::gainUp3:
                audioedit::applyGainDb (buffer, 3.0f);
                break;
            case BatchOperation::gainDown3:
                audioedit::applyGainDb (buffer, -3.0f);
                break;
            case BatchOperation::removeDc:
                audioedit::removeDcOffset (buffer);
                break;
            case BatchOperation::invertPhase:
                audioedit::invertPhase (buffer);
                break;
            case BatchOperation::trimSilence:
                buffer = audioedit::trimSilence (buffer, -60.0f);
                break;
            case BatchOperation::deClick:
                audioedit::deClick (buffer, 5.0f);
                break;
            case BatchOperation::deClip:
                audioedit::deClip (buffer);
                break;
            case BatchOperation::noiseGentle:
            case BatchOperation::noiseMedium:
            case BatchOperation::noiseStrong:
            {
                // The 2048-point restoration path needs at least one complete
                // frame. Very short one-shots pass through instead of inventing
                // a noise profile from padding.
                if (buffer.getNumSamples() < 2048 || sampleRate <= 0.0)
                    break;
                const int regionLength = juce::jmin (
                    buffer.getNumSamples(),
                    juce::jmax (2048, (int) std::round (sampleRate * 0.5)));
                const int start = audioedit::findQuietestRegion (buffer, regionLength);
                const auto profile = audioedit::computeNoiseProfile (
                    audioedit::extract (buffer, start, regionLength), 2048);
                const float amount = op == BatchOperation::noiseGentle ? 0.8f
                                   : op == BatchOperation::noiseMedium ? 1.3f : 2.0f;
                buffer = audioedit::noiseReduce (buffer, profile, amount);
                break;
            }
        }
        return buffer;
    }

    inline bool applyBatchChain (juce::AudioBuffer<float>& buffer, double sampleRate,
                                 const std::vector<BatchOperation>& chain,
                                 const std::function<bool()>& shouldCancel = {})
    {
        for (const auto op : chain)
        {
            if (shouldCancel && shouldCancel())
                return false;
            buffer = applyBatchOperation (std::move (buffer), sampleRate, op);
        }
        return ! shouldCancel || ! shouldCancel();
    }

    enum class BatchOutputFormat { wav24, flac24 };

    inline juce::String batchOutputExtension (BatchOutputFormat format)
    {
        return format == BatchOutputFormat::flac24 ? ".flac" : ".wav";
    }

    inline juce::File makeBatchDestination (const juce::File& source,
                                             const juce::File& outputFolder,
                                             juce::String suffix,
                                             BatchOutputFormat format,
                                             std::set<juce::String>& reservedPaths)
    {
        suffix = suffix.trim();
        if (suffix.isEmpty())
            suffix = "_processed";
        const auto stem = source.getFileNameWithoutExtension() + suffix;
        const auto extension = batchOutputExtension (format);

        for (int copy = 1; ; ++copy)
        {
            const auto numbered = copy == 1 ? stem : stem + " " + juce::String (copy);
            const auto candidate = outputFolder.getChildFile (numbered + extension);
            const auto path = candidate.getFullPathName();
            if (! candidate.exists() && reservedPaths.insert (path).second)
                return candidate;
        }
    }

    inline bool writeBatchAudioFile (const juce::AudioBuffer<float>& buffer,
                                     double sampleRate,
                                     const juce::File& destination,
                                     BatchOutputFormat format,
                                     juce::String& error)
    {
        error.clear();
        if (buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0 || sampleRate <= 0.0)
        {
            error = "The processed buffer is empty.";
            return false;
        }
        const auto directoryResult = destination.getParentDirectory().createDirectory();
        if (directoryResult.failed())
        {
            error = directoryResult.getErrorMessage();
            return false;
        }

        ExportFileTransaction transaction (destination);
        auto stream = transaction.createStream();
        if (stream == nullptr)
        {
            error = "Could not create the temporary output file.";
            return false;
        }

        std::unique_ptr<juce::AudioFormat> audioFormat;
        if (format == BatchOutputFormat::flac24)
            audioFormat = std::make_unique<juce::FlacAudioFormat>();
        else
            audioFormat = std::make_unique<juce::WavAudioFormat>();

        auto writer = audioFormat->createWriterFor (
            stream,
            juce::AudioFormatWriterOptions()
                .withSampleRate (sampleRate)
                .withNumChannels (buffer.getNumChannels())
                .withBitsPerSample (24));
        if (writer == nullptr)
        {
            error = "The selected output format rejected this channel/rate combination.";
            return false;
        }

        const bool wrote = writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        writer.reset();
        stream.reset();
        if (! wrote)
        {
            error = "Encoding failed before the file was complete.";
            return false;
        }
        if (! transaction.commit())
        {
            error = "The completed temporary file could not replace the destination.";
            return false;
        }
        return true;
    }
}
