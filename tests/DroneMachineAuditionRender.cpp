#include "instruments/dronemachine/DroneMachine.h"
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
constexpr int gapSamples = (int) (.2 * sampleRate);
struct Metrics { bool finite = true; float peak = 0, rms = 0; double dc = 0; };

juce::AudioBuffer<float> renderProgram (int program)
{
    dishsoap::DroneMachineProcessor processor;
    processor.setCurrentProgram (program);
    processor.prepareToPlay (sampleRate, blockSize);
    juce::AudioBuffer<float> output (2, sectionSamples);
    output.clear();
    for (int position = 0; position < sectionSamples; position += blockSize)
    {
        const int count = std::min (blockSize, sectionSamples - position);
        juce::MidiBuffer midi;
        const std::array<std::pair<int, int>, 4> anchors {{
            { 24000, 48 }, { 96000, 55 }, { 168000, 43 }, { 240000, 50 }
        }};
        for (const auto& [time, note] : anchors)
            if (time >= position && time < position + count)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, .8f), time - position);
        if (144000 >= position && 144000 < position + count)
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 80), 144000 - position);
        if (216000 >= position && 216000 < position + count)
            midi.addEvent (juce::MidiMessage::channelPressureChange (1, 72), 216000 - position);
        juce::AudioBuffer<float> block (2, count);
        block.clear();
        processor.processBlock (block, midi);
        for (int channel = 0; channel < 2; ++channel)
            output.copyFrom (channel, position, block, channel, 0, count);
    }
    return output;
}
Metrics measure (const juce::AudioBuffer<float>& audio)
{
    Metrics result;
    double square = 0, sum = 0;
    const double count = (double) audio.getNumChannels() * audio.getNumSamples();
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            const float value = audio.getSample (channel, sample);
            result.finite &= std::isfinite (value);
            result.peak = std::max (result.peak, std::abs (value));
            square += (double) value * value;
            sum += value;
        }
    result.rms = (float) std::sqrt (square / count);
    result.dc = sum / count;
    return result;
}

bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    if (! stream)
        return false;
    juce::WavAudioFormat format;
    auto writer = format.createWriterFor (stream,
        juce::AudioFormatWriterOptions().withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24));
    if (! writer || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
        return false;
    writer.reset();
    stream.reset();
    return true;
}
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const bool all = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    const auto outputFile = juce::File::getCurrentWorkingDirectory().getChildFile (
        argc > 1 && ! all ? argv[1] : "build/auditions/drone-machine/drone-machine-showcase.wav");
    outputFile.getParentDirectory().createDirectory();
    dishsoap::DroneMachineProcessor names;
    if (all)
    {
        bool valid = true;
        float quietest = 100, loudest = -100;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto audio = renderProgram (program);
            const auto metrics = measure (audio);
            const float rms = juce::Decibels::gainToDecibels (metrics.rms);
            quietest = std::min (quietest, rms);
            loudest = std::max (loudest, rms);
            std::cout << program << '\t' << names.getProgramName (program) << "\tpeak="
                      << juce::Decibels::gainToDecibels (metrics.peak) << "\trms=" << rms
                      << "\tdc=" << metrics.dc << '\n';
            valid &= metrics.finite && metrics.peak <= 1.0001f
                  && metrics.rms > 1.0e-5f && std::abs (metrics.dc) < .01;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n";
        return valid ? 0 : 4;
    }
    constexpr std::array<int, 9> programs { 1, 4, 7, 9, 12, 17, 21, 27, 31 };
    juce::AudioBuffer<float> showcase (2, (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    int destination = 0;
    for (int program : programs)
    {
        auto audio = renderProgram (program);
        const auto metrics = measure (audio);
        for (int channel = 0; channel < 2; ++channel)
        {
            audio.applyGainRamp (channel, 0, 600, 0, 1);
            audio.applyGainRamp (channel, sectionSamples - 1800, 1800, 1, 0);
            showcase.copyFrom (channel, destination, audio, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s " << names.getProgramName (program)
                  << " RMS " << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }
    const auto metrics = measure (showcase);
    if (! metrics.finite || ! writeWav (outputFile, showcase))
        return 3;
    std::cout << "Wrote " << outputFile.getFullPathName() << "\nPeak "
              << juce::Decibels::gainToDecibels (metrics.peak) << " dBFS, RMS "
              << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak <= 1.0001f ? 0 : 4;
}
