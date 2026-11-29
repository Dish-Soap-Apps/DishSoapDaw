#include "KeysAudition.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int sectionSamples = 5 * (int) sampleRate;
    constexpr int gapSamples = (int) (0.4 * sampleRate);

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (
            stream,
            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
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
    juce::ScopedJuceInitialiser_GUI juce;
    const bool all = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    dishsoap::KeysProcessor names;

    // Every program's level on its phrase: the numbers the bank's Output
    // values are calibrated from.
    if (all)
    {
        bool valid = true;
        float quietest = 100.0f, loudest = -100.0f;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto audio = keysaudition::renderProgram (program, sampleRate);
            float peak = 0.0f;
            bool finite = true;
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    finite &= std::isfinite (value);
                    peak = std::max (peak, std::abs (value));
                }
            const float rms = keysaudition::rmsDb (audio);
            quietest = std::min (quietest, rms);
            loudest = std::max (loudest, rms);
            std::cout << program << '\t' << names.getProgramName (program) << "\tpeak="
                      << juce::Decibels::gainToDecibels (peak) << "\trms=" << rms << '\n';
            valid &= finite && peak <= 1.0f && rms > -100.0f;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n";
        return valid ? 0 : 4;
    }

    const juce::File output = argc > 1
        ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
        : juce::File::getCurrentWorkingDirectory().getChildFile (
              "build/auditions/keys-production/dish-soap-keys-production.wav");
    output.getParentDirectory().createDirectory();

    constexpr std::array<int, 9> programs { 1, 3, 5, 7, 9, 12, 13, 14, 19 };
    juce::AudioBuffer<float> showcase (
        2, (int) programs.size() * sectionSamples + ((int) programs.size() - 1) * gapSamples);
    showcase.clear();
    int destination = 0;
    float peak = 0.0f;
    double sumSquares = 0.0;

    for (const int program : programs)
    {
        auto section = keysaudition::renderProgram (program, sampleRate);
        for (int channel = 0; channel < 2; ++channel)
        {
            section.applyGainRamp (channel, 0, 240, 0.0f, 1.0f);
            section.applyGainRamp (channel, sectionSamples - 1200, 1200, 1.0f, 0.0f);
            showcase.copyFrom (channel, destination, section, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s  " << names.getProgramName (program) << '\n';
        destination += sectionSamples + gapSamples;
    }

    for (int channel = 0; channel < showcase.getNumChannels(); ++channel)
        for (int sample = 0; sample < showcase.getNumSamples(); ++sample)
        {
            const float value = showcase.getSample (channel, sample);
            if (! std::isfinite (value)) return 2;
            peak = std::max (peak, std::abs (value));
            sumSquares += (double) value * value;
        }
    const double rms = std::sqrt (sumSquares /
        (double) (showcase.getNumChannels() * showcase.getNumSamples()));
    if (! writeWav (output, showcase)) return 3;
    std::cout << "Wrote " << output.getFullPathName() << "\nPeak " << juce::Decibels::gainToDecibels (peak)
              << " dBFS, RMS " << juce::Decibels::gainToDecibels ((float) rms) << " dBFS\n";
    return peak > 0.0f && peak <= 1.0f ? 0 : 4;
}
