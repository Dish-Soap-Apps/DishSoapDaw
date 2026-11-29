#include "effects/granulator/Granulator.h"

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
    constexpr int gapSamples = (int) (0.35 * sampleRate);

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
        std::uint32_t random = 0x534f5552u;
        const std::array<std::array<float, 3>, 3> chords {{
            {{ 110.0f, 164.81f, 220.0f }},
            {{ 130.81f, 196.0f, 261.63f }},
            {{ 98.0f, 146.83f, 220.0f }}
        }};
        for (int sample = 0; sample < sectionSamples; ++sample)
        {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = ((float) (random & 0x00ffffffu) / 8388608.0f - 1.0f);
            const double time = (double) sample / sampleRate;
            const int chord = ((int) time) % (int) chords.size();
            float tone = 0.0f;
            for (int partial = 0; partial < 3; ++partial)
                tone += 0.07f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * chords[(size_t) chord][(size_t) partial] * time);
            const double beatPhase = std::fmod (time, 0.25);
            const float pluck = (float) std::exp (-beatPhase * 22.0)
                              * (0.07f * noise + 0.05f * (float) std::sin (
                                  juce::MathConstants<double>::twoPi * 880.0 * time));
            const float left = tone * (0.55f + 0.45f * (float) std::exp (-beatPhase * 4.0)) + pluck;
            const float right = tone * (0.58f + 0.42f * (float) std::exp (-beatPhase * 3.6))
                              + pluck * 0.82f;
            source.setSample (0, sample, left);
            source.setSample (1, sample, right);
        }
        return source;
    }

    juce::AudioBuffer<float> renderProgram (const juce::AudioBuffer<float>& source,
                                             int program, bool freezeHalfway)
    {
        dishsoap::GranulatorProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> rendered (2, sectionSamples);
        rendered.clear();
        juce::MidiBuffer midi;
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            if (freezeHalfway && position == 3 * (int) sampleRate)
            {
                auto* parameter = processor.getState().getParameter ("freeze");
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (1.0f));
            }
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, source, channel, position, count);
            if (freezeHalfway && position >= 3 * (int) sampleRate)
                block.clear();
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                rendered.copyFrom (channel, position, block, channel, 0, count);
        }
        return rendered;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio)
    {
        Metrics result;
        double sumSquares = 0.0, sum = 0.0;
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
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (
                                  audio, 0, audio.getNumSamples()))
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
              "build/auditions/granulator/granulator-showcase.wav");
    output.getParentDirectory().createDirectory();

    const auto source = makeSource();
    if (allPresets)
    {
        dishsoap::GranulatorProcessor names;
        bool valid = true;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto rendered = renderProgram (source, program, false);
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
    constexpr std::array<int, 8> programs { 1, 2, 3, 4, 5, 10, 17, 23 };
    juce::AudioBuffer<float> showcase (
        2, sectionSamples + (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    for (int channel = 0; channel < 2; ++channel)
        showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);

    dishsoap::GranulatorProcessor names;
    std::cout << "0s  Dry source\n";
    int destination = sectionSamples + gapSamples;
    for (const int program : programs)
    {
        const bool freeze = program == 4;
        auto section = renderProgram (source, program, freeze);
        const auto sectionMetrics = measure (section);
        for (int channel = 0; channel < 2; ++channel)
        {
            section.applyGainRamp (channel, 0, 240, 0.0f, 1.0f);
            section.applyGainRamp (channel, sectionSamples - 1200, 1200, 1.0f, 0.0f);
            showcase.copyFrom (channel, destination, section, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s  " << names.getProgramName (program)
                  << (freeze ? " (input removed at 3s; memory frozen)" : "")
                  << "  RMS " << juce::Decibels::gainToDecibels (sectionMetrics.rms)
                  << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }

    float peak = 0.0f;
    double sumSquares = 0.0, sum = 0.0;
    for (int channel = 0; channel < showcase.getNumChannels(); ++channel)
        for (int sample = 0; sample < showcase.getNumSamples(); ++sample)
        {
            const float value = showcase.getSample (channel, sample);
            if (! std::isfinite (value)) return 2;
            peak = std::max (peak, std::abs (value));
            sumSquares += (double) value * value;
            sum += value;
        }
    const double count = (double) showcase.getNumChannels() * showcase.getNumSamples();
    const float rms = (float) std::sqrt (sumSquares / count);
    const double dc = sum / count;
    if (! writeWav (output, showcase)) return 3;
    std::cout << "Wrote " << output.getFullPathName()
              << "\nPeak " << juce::Decibels::gainToDecibels (peak)
              << " dBFS, RMS " << juce::Decibels::gainToDecibels (rms)
              << " dBFS, DC " << dc << '\n';
    return peak > 0.001f && peak <= 1.0001f && std::abs (dc) < 0.01 ? 0 : 4;
}
