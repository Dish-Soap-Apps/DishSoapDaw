#pragma once

#include "VocalBackgroundWork.h"
#include "VocalEditorSession.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace dishsoap::vocal_preparation
{
    struct Request
    {
        juce::File file;
        juce::Time modified;
        juce::int64 bytes = 0;
        juce::ValueTree analysis; // detached, read-only cache snapshot

        bool mediaUnchanged() const
        {
            return file.existsAsFile() && file.getSize() == bytes
                && file.getLastModificationTime() == modified;
        }
    };

    struct Result
    {
        std::shared_ptr<const VocalEditorSession::PreparedSource> source;
        juce::String error;
    };

    inline Result load (const Request& request, vocal_background::Context& context)
    {
        if (context.shouldCancel()) return {};
        if (! request.mediaUnchanged()) return { {}, "The vocal source file changed or is missing." };
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (request.file));
        if (reader == nullptr) return { {}, "The vocal source could not be decoded." };
        if (reader->lengthInSamples <= 0 || reader->lengthInSamples > vocal_project::maximumDecodedSamples
            || reader->numChannels == 0 || reader->numChannels > vocal_project::maximumDecodedChannels
            || (double) reader->lengthInSamples * reader->numChannels > 100000000.0
            || ! std::isfinite (reader->sampleRate) || reader->sampleRate < 8000 || reader->sampleRate > 768000)
            return { {}, "This source exceeds the safe vocal-analysis size/rate. Consolidate or split it first." };

        juce::AudioBuffer<float> decoded ((int) reader->numChannels, (int) reader->lengthInSamples);
        constexpr int block = 32768;
        std::vector<float*> channels ((size_t) decoded.getNumChannels());
        for (int first = 0; first < decoded.getNumSamples(); first += block)
        {
            if (context.shouldCancel()) return {};
            const int count = juce::jmin (block, decoded.getNumSamples() - first);
            for (int channel = 0; channel < decoded.getNumChannels(); ++channel)
                channels[(size_t) channel] = decoded.getWritePointer (channel, first);
            if (! reader->read (channels.data(), decoded.getNumChannels(), first, count))
                return { {}, "The complete vocal source could not be read safely." };
            context.report (.45f * (float) (first + count) / (float) decoded.getNumSamples());
        }
        auto prepared = VocalEditorSession::PreparedSource::prepare (
            std::move (decoded), reader->sampleRate, request.analysis,
            [&context] { return context.shouldCancel(); },
            [&context] (float value) { context.report (.45f + .55f * value); });
        if (context.shouldCancel()) return {};
        if (! request.mediaUnchanged()) return { {}, "The vocal source changed while it was being read." };
        if (prepared == nullptr) return { {}, "The source contains invalid or unbounded vocal audio." };
        return { std::move (prepared), {} };
    }
}
