#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <cmath>
#include <limits>

namespace dishsoap
{
    // Helpers for loading audio files and embedding sample audio in plugin
    // state, so a sampler/drum preset (or a saved project) restores the actual
    // sound, not just a fragile file path. Shared by sampler + drum machine.
    struct LoadedAudio
    {
        std::shared_ptr<juce::AudioBuffer<float>> buffer;
        double sampleRate = 44100.0;
        juce::String name;
    };

    inline bool validSampleDimensions (const juce::AudioFormatReader& reader)
    {
        // Validate before narrowing int64 frame counts or allocating decoded
        // storage. This also bounds malicious compressed audio in preset state.
        constexpr juce::int64 maxFloatSamples = 256LL * 1024 * 1024;
        return std::isfinite (reader.sampleRate) && reader.sampleRate > 0.0 && reader.sampleRate <= 768000.0
            && reader.numChannels > 0 && reader.numChannels <= 64
            && reader.lengthInSamples > 0 && reader.lengthInSamples <= std::numeric_limits<int>::max()
            && reader.lengthInSamples <= maxFloatSamples / reader.numChannels;
    }

    inline LoadedAudio loadAudioFile (juce::AudioFormatManager& formats, const juce::File& file)
    {
        LoadedAudio result;
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || ! validSampleDimensions (*reader))
            return result;

        result.buffer = std::make_shared<juce::AudioBuffer<float>> (
            (int) reader->numChannels, (int) reader->lengthInSamples);
        if (! reader->read (result.buffer.get(), 0, (int) reader->lengthInSamples, 0, true, true))
            return {};
        result.sampleRate = reader->sampleRate;
        result.name = file.getFileNameWithoutExtension();
        return result;
    }

    // Float WAV → base64 preserves the exact source samples and headroom when
    // presets/projects embed audio. Readers still accept earlier 16-bit states.
    // ── Audio clipboard, shared across processes ─────────────────────────────
    // The DAW and Dish Soap Audio are separate PROCESSES, so an in-memory
    // clipboard could never be shared between them. A WAV at a known temp path
    // can be, costs nothing to implement, and survives one app being restarted
    // mid-edit. 32-bit float, because a clipboard must not lose precision on
    // the way between two editors.
    inline juce::File audioClipboardFile()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("DishSoapAudioClipboard.wav");
    }

    inline bool writeAudioClipboard (const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        if (buffer.getNumSamples() <= 0 || sampleRate <= 0.0)
            return false;

        auto file = audioClipboardFile();
        file.deleteFile();

        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream,
            juce::AudioFormatWriterOptions()
                .withSampleRate (sampleRate)
                .withNumChannels (buffer.getNumChannels())
                .withBitsPerSample (32));
        if (writer == nullptr)
            return false;

        return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }

    inline LoadedAudio readAudioClipboard (juce::AudioFormatManager& formats)
    {
        return loadAudioFile (formats, audioClipboardFile());
    }

    inline juce::String encodeAudioBase64 (const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        if (buffer.getNumSamples() == 0)
            return {};

        juce::MemoryBlock block;
        {
            std::unique_ptr<juce::OutputStream> stream (new juce::MemoryOutputStream (block, false));
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor (stream,
                juce::AudioFormatWriterOptions()
                    .withSampleRate (sampleRate)
                    .withNumChannels (buffer.getNumChannels())
                    .withBitsPerSample (32)
                    .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            if (writer != nullptr)
                writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        }
        return block.toBase64Encoding();
    }

    inline LoadedAudio decodeAudioBase64 (juce::AudioFormatManager& formats, const juce::String& base64,
                                          double maximumSeconds = std::numeric_limits<double>::infinity(),
                                          unsigned int maximumChannels = 64,
                                          double maximumRate = 768000.0)
    {
        LoadedAudio result;
        juce::MemoryBlock block;
        if (! block.fromBase64Encoding (base64) || block.getSize() == 0)
            return result;

        std::unique_ptr<juce::AudioFormatReader> reader (
            formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (block, false)));
        if (reader == nullptr || ! validSampleDimensions (*reader)
            || reader->numChannels > maximumChannels || reader->sampleRate > maximumRate
            || (double) reader->lengthInSamples / reader->sampleRate > maximumSeconds)
            return result;

        result.buffer = std::make_shared<juce::AudioBuffer<float>> (
            (int) reader->numChannels, (int) reader->lengthInSamples);
        if (! reader->read (result.buffer.get(), 0, (int) reader->lengthInSamples, 0, true, true))
            return {};
        result.sampleRate = reader->sampleRate;
        return result;
    }
}
