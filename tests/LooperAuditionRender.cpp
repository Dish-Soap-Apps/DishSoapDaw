#include "effects/looper/Looper.h"
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 128;
    constexpr int captureSamples = 2 * static_cast<int> (sampleRate);
    constexpr int playbackSamples = 3 * static_cast<int> (sampleRate);
    constexpr int sectionSamples = captureSamples + playbackSamples;
    constexpr int gapSamples = static_cast<int> (.25 * sampleRate);

    struct Metrics { bool finite = true; float peak = 0, rms = 0; double dc = 0; };

    float sourceSample (int sample, int channel)
    {
        const double time = static_cast<double> (sample) / sampleRate;
        const double beat = std::fmod (time, .5);
        const float pluck = static_cast<float> (std::exp (-beat * 8.0));
        const double fundamental = channel == 0 ? 147.0 : 196.0;
        const float phrase = .12f * static_cast<float> (std::sin (
            juce::MathConstants<double>::twoPi * fundamental * time))
            + .05f * static_cast<float> (std::sin (
                juce::MathConstants<double>::twoPi * fundamental * 2.0 * time))
            + .022f * static_cast<float> (std::sin (
                juce::MathConstants<double>::twoPi * fundamental * 5.0 * time));
        return phrase * (.52f + .48f * pluck);
    }

    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float> audio (2, sectionSamples);
        for (int channel = 0; channel < 2; ++channel)
            for (int sample = 0; sample < sectionSamples; ++sample)
                audio.setSample (channel, sample, sourceSample (sample, channel));
        return audio;
    }

    juce::AudioBuffer<float> renderProgram (int program)
    {
        dishsoap::LooperProcessor processor; processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize); processor.requestRecord();
        juce::AudioBuffer<float> output (2, sectionSamples); output.clear(); juce::MidiBuffer midi;
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count); block.clear();
            if (position < captureSamples)
                for (int channel = 0; channel < 2; ++channel)
                    for (int sample = 0; sample < count; ++sample)
                        block.setSample (channel, sample, sourceSample (position + sample, channel));
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, position, block, channel, 0, count);
        }
        return output;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio, int start = 0,
                     int count = sectionSamples)
    {
        Metrics result; double square = 0, sum = 0;
        const double values = static_cast<double> (audio.getNumChannels()) * count;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = start; sample < start + count; ++sample)
            {
                const float value = audio.getSample (channel, sample);
                result.finite = result.finite && std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                square += static_cast<double> (value) * value; sum += value;
            }
        result.rms = static_cast<float> (std::sqrt (square / values));
        result.dc = sum / values; return result;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile(); std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        if (! stream) return false;
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24));
        if (! writer || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return false;
        writer.reset(); stream.reset(); return true;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const bool all = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    const auto outputFile = juce::File::getCurrentWorkingDirectory().getChildFile (
        argc > 1 && ! all ? argv[1] : "build/auditions/looper/looper-showcase.wav");
    outputFile.getParentDirectory().createDirectory(); dishsoap::LooperProcessor names;
    if (all)
    {
        bool valid = true; float quietest = 100, loudest = -100;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto audio = renderProgram (program);
            const auto metrics = measure (audio, captureSamples, playbackSamples);
            const float rms = juce::Decibels::gainToDecibels (metrics.rms);
            quietest = std::min (quietest, rms); loudest = std::max (loudest, rms);
            std::cout << program << '\t' << names.getProgramName (program)
                      << "\tpeak=" << juce::Decibels::gainToDecibels (metrics.peak)
                      << "\trms=" << rms << "\tdc=" << metrics.dc << '\n';
            valid = valid && metrics.finite && metrics.peak <= 1.0001f
                && metrics.rms > 1.0e-5f && std::abs (metrics.dc) < .01;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n";
        return valid ? 0 : 4;
    }

    constexpr std::array<int, 8> programs { 1, 3, 4, 8, 11, 14, 18, 23 };
    const auto source = makeSource();
    juce::AudioBuffer<float> showcase (
        2, sectionSamples + static_cast<int> (programs.size()) * (sectionSamples + gapSamples));
    showcase.clear();
    for (int channel = 0; channel < 2; ++channel)
        showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);
    std::cout << "0s Dry source phrase\n"; int destination = sectionSamples + gapSamples;
    for (int program : programs)
    {
        auto audio = renderProgram (program);
        const auto metrics = measure (audio, captureSamples, playbackSamples);
        for (int channel = 0; channel < 2; ++channel)
        {
            audio.applyGainRamp (channel, 0, 240, 0, 1);
            audio.applyGainRamp (channel, sectionSamples - 1000, 1000, 1, 0);
            showcase.copyFrom (channel, destination, audio, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s " << names.getProgramName (program)
                  << " playback RMS " << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }
    const auto metrics = measure (showcase, 0, showcase.getNumSamples());
    if (! metrics.finite || ! writeWav (outputFile, showcase)) return 3;
    std::cout << "Wrote " << outputFile.getFullPathName() << "\nPeak "
              << juce::Decibels::gainToDecibels (metrics.peak) << " dBFS, RMS "
              << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak <= 1.0001f ? 0 : 4;
}
