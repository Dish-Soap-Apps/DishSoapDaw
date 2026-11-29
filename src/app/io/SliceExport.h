#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>
#include <vector>

namespace dishsoap::slice_export
{
    // Saving slices as separate WAV files: "<name> 01.wav", "<name> 02.wav"...
    // in one folder, numbered so they sort in order in the samples browser.

    inline juce::String baseName (const juce::String& wanted)
    {
        auto name = juce::File::createLegalFileName (wanted.trim()).trim();
        while (name.startsWithChar ('.'))
            name = name.substring (1).trim();
        return name.isNotEmpty() ? name : juce::String ("Slices");
    }

    inline juce::String sliceName (const juce::String& base, int index, int count)
    {
        const int digits = juce::jmax (2, juce::String (juce::jmax (1, count)).length());
        return base + " " + juce::String (index + 1).paddedLeft ('0', digits);
    }

    // <samples folder>/Slices/<name>
    inline juce::File defaultFolder (const juce::File& samplesFolder, const juce::String& name)
    {
        return samplesFolder.getChildFile ("Slices").getChildFile (baseName (name));
    }

    inline juce::Array<juce::File> targetFiles (const juce::File& folder, const juce::String& name, int count)
    {
        juce::Array<juce::File> files;
        const auto base = baseName (name);
        for (int i = 0; i < count; ++i)
            files.add (folder.getChildFile (sliceName (base, i, count) + ".wav"));
        return files;
    }

    inline juce::Array<juce::File> existingFiles (const juce::Array<juce::File>& targets)
    {
        juce::Array<juce::File> existing;
        for (const auto& file : targets)
            if (file.exists())
                existing.add (file);
        return existing;
    }

    // 24-bit PCM, or 32-bit float when the audio goes past full scale (a
    // rendered clip can), so saving never clips what was heard.
    inline int bitsFor (const juce::AudioBuffer<float>& audio)
    {
        for (int c = 0; c < audio.getNumChannels(); ++c)
            if (audio.getMagnitude (c, 0, audio.getNumSamples()) > 1.0f)
                return 32;
        return 24;
    }

    struct Result
    {
        juce::Array<juce::File> written;
        juce::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    // Writes every slice or none: each goes to a temporary file beside its
    // target first, and only when all of them are written do they replace
    // the targets. `keepGoing` (optional) reports progress and can cancel.
    inline Result write (const juce::File& folder, const juce::String& name,
                         const std::vector<juce::AudioBuffer<float>>& slices, double sampleRate,
                         const std::function<bool (double)>& keepGoing = {})
    {
        Result result;
        if (slices.empty() || sampleRate <= 0.0)
        {
            result.error = "There are no slices to save.";
            return result;
        }
        if (! folder.isDirectory() && ! folder.createDirectory())
        {
            result.error = "Couldn't create the folder " + folder.getFullPathName() + ".";
            return result;
        }

        const auto targets = targetFiles (folder, name, (int) slices.size());
        std::vector<std::unique_ptr<juce::TemporaryFile>> temporaries;
        juce::WavAudioFormat wav;
        for (size_t i = 0; i < slices.size(); ++i)
        {
            if (keepGoing != nullptr && ! keepGoing ((double) i / (double) slices.size()))
            {
                result.error = "Saving was cancelled; no files were written.";
                return result;
            }
            const auto& audio = slices[i];
            auto temporary = std::make_unique<juce::TemporaryFile> (targets[(int) i]);
            bool written = false;
            {
                std::unique_ptr<juce::OutputStream> stream = temporary->getFile().createOutputStream();
                const int bits = bitsFor (audio);
                auto options = juce::AudioFormatWriterOptions()
                                   .withSampleRate (sampleRate)
                                   .withNumChannels (audio.getNumChannels())
                                   .withBitsPerSample (bits);
                if (bits == 32)
                    options = options.withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
                if (stream != nullptr)
                    if (auto writer = wav.createWriterFor (stream, options))
                        written = writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())
                               && writer->flush();
            }
            if (! written)
            {
                result.error = "Couldn't write " + targets[(int) i].getFileName()
                             + ". Check that the folder is writable and has free space.";
                return result;   // the temporary files delete themselves
            }
            temporaries.push_back (std::move (temporary));
        }

        for (size_t i = 0; i < temporaries.size(); ++i)
        {
            if (! temporaries[i]->overwriteTargetFileWithTemporary())
            {
                result.error = "Couldn't replace " + targets[(int) i].getFileName() + ".";
                return result;
            }
            result.written.add (targets[(int) i]);
        }
        return result;
    }
}
