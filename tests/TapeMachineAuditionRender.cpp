#include "effects/tapemachine/TapeMachine.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 128;
    constexpr int sectionSamples = 6 * (int) sampleRate;
    constexpr int gapSamples = (int) (0.30 * sampleRate);

    struct Metrics
    {
        bool finite = true;
        float peak = 0.0f;
        float rms = 0.0f;
        double dc = 0.0;
    };

    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float> source (2, sectionSamples);
        std::uint32_t random = 0x5245454cu;
        constexpr std::array<float, 4> bassNotes { 73.42f, 87.31f, 110.0f, 98.0f };
        for (int sample = 0; sample < sectionSamples; ++sample)
        {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = (float) (random & 0x00ffffffu) / 8388608.0f - 1.0f;
            const double time = (double) sample / sampleRate;
            const int beat = (int) (time * 4.0);
            const float bassFrequency = bassNotes[(size_t) ((beat / 2) % 4)];
            const float bassEnvelope = (float) std::exp (-std::fmod (time, 0.5) * 3.7);
            const float bass = bassEnvelope
                * (0.13f * (float) std::sin (juce::MathConstants<double>::twoPi * bassFrequency * time)
                   + 0.035f * (float) std::sin (juce::MathConstants<double>::twoPi * bassFrequency * 2.0 * time));
            const float chord = 0.038f * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * time)
                              + 0.032f * (float) std::sin (juce::MathConstants<double>::twoPi * 277.18 * time)
                              + 0.028f * (float) std::sin (juce::MathConstants<double>::twoPi * 329.63 * time);
            const double eighth = std::fmod (time, 0.25);
            const float transientEnvelope = (float) std::exp (-eighth * 34.0);
            const float percussion = transientEnvelope * (noise * 0.095f
                + 0.035f * (float) std::sin (juce::MathConstants<double>::twoPi * 1320.0 * time));
            source.setSample (0, sample, bass + chord + percussion);
            source.setSample (1, sample, bass * 0.91f + chord * 1.04f + percussion * 0.82f);
        }
        return source;
    }

    juce::AudioBuffer<float> renderProgram (const juce::AudioBuffer<float>& source, int program)
    {
        dishsoap::TapeMachineProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> rendered (2, sectionSamples);
        juce::MidiBuffer midi;
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, source, channel, position, count);
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                rendered.copyFrom (channel, position, block, channel, 0, count);
        }
        return rendered;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio)
    {
        Metrics result;
        double sumSquares = 0.0;
        double sum = 0.0;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const float value = audio.getSample (channel, sample);
                result.finite = result.finite && std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                sumSquares += (double) value * value;
                sum += value;
            }
        const double count = (double) audio.getNumChannels() * audio.getNumSamples();
        result.rms = (float) std::sqrt (sumSquares / count);
        result.dc = sum / count;
        return result;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (
            stream, juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                .withNumChannels (2).withBitsPerSample (24));
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return false;
        writer.reset();
        stream.reset();
        return true;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const bool allPresets = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    const juce::File output = argc > 1 && ! allPresets
        ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
        : juce::File::getCurrentWorkingDirectory().getChildFile (
              "build/auditions/tapemachine/tape-machine-showcase.wav");
    output.getParentDirectory().createDirectory();

    const auto source = makeSource();
    dishsoap::TapeMachineProcessor names;
    if (allPresets)
    {
        bool valid = true;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto rendered = renderProgram (source, program);
            const auto metrics = measure (rendered);
            std::cout << program << '\t' << names.getProgramName (program)
                      << "\tpeak=" << juce::Decibels::gainToDecibels (metrics.peak)
                      << "\trms=" << juce::Decibels::gainToDecibels (metrics.rms)
                      << "\tdc=" << metrics.dc << '\n';
            valid = valid && metrics.finite && metrics.peak > 0.001f
                && metrics.peak <= 1.0001f && metrics.rms > 1.0e-5f
                && std::abs (metrics.dc) < 0.01;
        }
        return valid ? 0 : 4;
    }

    constexpr std::array<int, 8> programs { 1, 2, 4, 6, 10, 16, 19, 21 };
    juce::AudioBuffer<float> showcase (
        2, sectionSamples + (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    for (int channel = 0; channel < 2; ++channel)
        showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);

    std::cout << "0s  Dry source\n";
    int destination = sectionSamples + gapSamples;
    for (const int program : programs)
    {
        auto section = renderProgram (source, program);
        const auto metrics = measure (section);
        for (int channel = 0; channel < 2; ++channel)
        {
            section.applyGainRamp (channel, 0, 240, 0.0f, 1.0f);
            section.applyGainRamp (channel, sectionSamples - 1200, 1200, 1.0f, 0.0f);
            showcase.copyFrom (channel, destination, section, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s  " << names.getProgramName (program)
                  << "  RMS " << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }

    const auto metrics = measure (showcase);
    if (! metrics.finite) return 2;
    if (! writeWav (output, showcase)) return 3;
    std::cout << "Wrote " << output.getFullPathName()
              << "\nPeak " << juce::Decibels::gainToDecibels (metrics.peak)
              << " dBFS, RMS " << juce::Decibels::gainToDecibels (metrics.rms)
              << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak > 0.001f && metrics.peak <= 1.0001f
        && std::abs (metrics.dc) < 0.01 ? 0 : 4;
}
