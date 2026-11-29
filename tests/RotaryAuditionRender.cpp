#include "effects/rotary/Rotary.h"
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 128;
    constexpr int sectionSamples = 5 * (int) sampleRate;
    constexpr int gapSamples = (int) (0.25 * sampleRate);

    struct Metrics { bool finite = true; float peak = 0, rms = 0; double dc = 0; };

    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float> audio (2, sectionSamples);
        constexpr std::array<double, 4> roots { 110.0, 130.8128, 98.0, 146.8324 };
        for (int sample = 0; sample < sectionSamples; ++sample)
        {
            const double time = (double) sample / sampleRate;
            const double root = roots[(size_t) juce::jlimit (0, 3, (int) (time / 1.25))];
            const float keyClick = 0.018f * (float) std::exp (-std::fmod (time, 0.625) * 70.0)
                                   * (float) std::sin (juce::MathConstants<double>::twoPi * 2200.0 * time);
            float organ = 0.0f;
            for (int harmonic = 1; harmonic <= 8; ++harmonic)
                organ += (0.085f / (float) harmonic) * (float) std::sin (
                    juce::MathConstants<double>::twoPi * root * harmonic * time);
            organ += 0.045f * (float) std::sin (
                juce::MathConstants<double>::twoPi * root * 1.5 * time);
            const float value = organ + keyClick;
            audio.setSample (0, sample, value);
            audio.setSample (1, sample, value * 0.94f);
        }
        return audio;
    }

    juce::AudioBuffer<float> renderProgram (const juce::AudioBuffer<float>& source, int program)
    {
        dishsoap::RotaryProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> output (2, sectionSamples);
        juce::MidiBuffer midi;
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, source, channel, position, count);
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, position, block, channel, 0, count);
        }
        return output;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio)
    {
        Metrics result;
        double sumSquares = 0.0, sum = 0.0;
        const double samples = (double) audio.getNumChannels() * audio.getNumSamples();
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const float value = audio.getSample (channel, sample);
                result.finite = result.finite && std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                sumSquares += (double) value * value;
                sum += value;
            }
        result.rms = (float) std::sqrt (sumSquares / samples);
        result.dc = sum / samples;
        return result;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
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
    const auto output = juce::File::getCurrentWorkingDirectory().getChildFile (
        argc > 1 && ! all ? argv[1] : "build/auditions/rotary/rotary-showcase.wav");
    output.getParentDirectory().createDirectory();
    const auto source = makeSource();
    dishsoap::RotaryProcessor names;

    if (all)
    {
        bool valid = true;
        float quietest = 100.0f, loudest = -100.0f;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            auto audio = renderProgram (source, program);
            const auto metrics = measure (audio);
            const float rmsDb = juce::Decibels::gainToDecibels (metrics.rms);
            quietest = std::min (quietest, rmsDb); loudest = std::max (loudest, rmsDb);
            std::cout << program << '\t' << names.getProgramName (program)
                      << "\tpeak=" << juce::Decibels::gainToDecibels (metrics.peak)
                      << "\trms=" << rmsDb << "\tdc=" << metrics.dc << '\n';
            valid = valid && metrics.finite && metrics.peak <= 1.0001f
                    && metrics.rms > 1.0e-5f && std::abs (metrics.dc) < 0.01;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n";
        return valid ? 0 : 4;
    }

    constexpr std::array<int, 8> programs { 1, 2, 4, 6, 8, 16, 18, 23 };
    juce::AudioBuffer<float> showcase (2, sectionSamples
        + (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    for (int channel = 0; channel < 2; ++channel)
        showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);
    std::cout << "0s Dry organ source\n";
    int destination = sectionSamples + gapSamples;
    for (int program : programs)
    {
        auto audio = renderProgram (source, program);
        const auto metrics = measure (audio);
        for (int channel = 0; channel < 2; ++channel)
        {
            audio.applyGainRamp (channel, 0, 240, 0, 1);
            audio.applyGainRamp (channel, sectionSamples - 1000, 1000, 1, 0);
            showcase.copyFrom (channel, destination, audio, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s " << names.getProgramName (program)
                  << " RMS " << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }
    const auto metrics = measure (showcase);
    if (! metrics.finite || ! writeWav (output, showcase)) return 3;
    std::cout << "Wrote " << output.getFullPathName()
              << "\nPeak " << juce::Decibels::gainToDecibels (metrics.peak)
              << " dBFS, RMS " << juce::Decibels::gainToDecibels (metrics.rms)
              << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak <= 1.0001f ? 0 : 4;
}
