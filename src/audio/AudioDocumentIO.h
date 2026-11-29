#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include "core/ExportFileTransaction.h"

namespace dishsoap::audio_document
{
    enum class Format { unsupported, wav, aiff, flac };
    struct Encoding
    {
        Format format = Format::unsupported;
        int bits = 24;
        bool floatingPoint = false;
        juce::StringPairArray metadata;
    };

    inline Format formatForFile (const juce::File& file)
    {
        if (file.hasFileExtension ("wav;wave")) return Format::wav;
        if (file.hasFileExtension ("aif;aiff")) return Format::aiff;
        if (file.hasFileExtension ("flac")) return Format::flac;
        return Format::unsupported;
    }

    inline std::unique_ptr<juce::AudioFormat> makeFormat (Format format)
    {
        switch (format)
        {
            case Format::wav: return std::make_unique<juce::WavAudioFormat>();
            case Format::aiff: return std::make_unique<juce::AiffAudioFormat>();
            case Format::flac: return std::make_unique<juce::FlacAudioFormat>();
            case Format::unsupported: return {};
        }
        return {};
    }

    inline bool supported (const Encoding& encoding)
    {
        const auto format = makeFormat (encoding.format);
        return format != nullptr && format->getPossibleBitDepths().contains (encoding.bits)
            && (! encoding.floatingPoint || (encoding.format == Format::wav && encoding.bits == 32));
    }

    inline Encoding readEncoding (const juce::AudioFormatReader& reader)
    {
        Encoding result;
        for (auto format : { Format::wav, Format::aiff, Format::flac })
            if (reader.getFormatName() == makeFormat (format)->getFormatName()) result.format = format;
        result.bits = (int) reader.bitsPerSample;
        result.floatingPoint = reader.usesFloatingPointData;
        result.metadata = reader.metadataValues;
        return result;
    }

    inline bool canOverwrite (const Encoding& encoding, const juce::File& file)
    {
        return supported (encoding) && formatForFile (file) == encoding.format;
    }

    inline Encoding saveAsEncoding (const Encoding& source, const juce::File& file)
    {
        auto result = source;
        result.format = formatForFile (file);
        if (source.format != result.format) result.metadata.clear();
        if (! supported (result))
        {
            result.bits = 24;
            result.floatingPoint = false;
        }
        return result;
    }

    // The format parameter also lets regressions inject encoder failures into
    // this exact output path, without corrupting a disk or a user's recording.
    inline bool writeWithFormat (const juce::AudioBuffer<float>& audio, double rate,
                                const juce::File& file, const Encoding& encoding,
                                juce::AudioFormat& format)
    {
        if (audio.getNumSamples() <= 0 || audio.getNumChannels() <= 0
            || ! std::isfinite (rate) || rate <= 0.0 || ! canOverwrite (encoding, file))
            return false;
        ExportFileTransaction transaction (file);
        auto stream = transaction.createStream();
        if (stream == nullptr) return false;
        auto options = juce::AudioFormatWriterOptions()
            .withSampleRate (rate).withNumChannels (audio.getNumChannels())
            .withBitsPerSample (encoding.bits)
            .withSampleFormat (encoding.floatingPoint
                ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                : juce::AudioFormatWriterOptions::SampleFormat::integral);
        for (int i = 0; i < encoding.metadata.size(); ++i)
            options = options.withMetadata (encoding.metadata.getAllKeys()[i],
                                            encoding.metadata.getAllValues()[i]);
        auto writer = format.createWriterFor (stream, options);
        if (writer == nullptr) return false;
        bool wrote = false;
        if (encoding.bits <= 16 && ! encoding.floatingPoint)
        {
            auto dithered = audio;
            juce::Random random (0x515ED17);
            const float lsb = std::ldexp (1.0f, 1 - encoding.bits);
            for (int ch = 0; ch < dithered.getNumChannels(); ++ch)
                for (int i = 0; i < dithered.getNumSamples(); ++i)
                    dithered.getWritePointer (ch)[i] += (random.nextFloat() - random.nextFloat()) * lsb;
            wrote = writer->writeFromAudioSampleBuffer (dithered, 0, dithered.getNumSamples());
        }
        else
            wrote = writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        writer.reset(); // finish headers while the transaction still owns/checks the disk stream
        stream.reset();
        return wrote && transaction.commit();
    }

    inline bool write (const juce::AudioBuffer<float>& audio, double rate,
                       const juce::File& file, const Encoding& encoding)
    {
        auto format = makeFormat (encoding.format);
        return format != nullptr && writeWithFormat (audio, rate, file, encoding, *format);
    }
}
