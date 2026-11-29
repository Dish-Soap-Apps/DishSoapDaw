#include "instruments/breathengine/BreathEngine.h"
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
    constexpr int gapSamples = (int) (.2 * sampleRate);
    struct Metrics { bool finite = true; float peak = 0.0f, rms = 0.0f; double dc = 0.0; };
    struct Note { int start, length, number; float velocity; };
    constexpr std::array<Note, 8> phrase {{
        {0,24000,55,.64f}, {25000,23500,60,.76f}, {49500,23500,62,.82f},
        {74000,30000,64,.90f}, {105000,22500,67,.86f}, {128500,22500,65,.78f},
        {152000,25000,62,.72f}, {178000,42000,60,.88f}
    }};

    juce::AudioBuffer<float> renderProgram (int program)
    {
        dishsoap::BreathEngineProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> output (2, sectionSamples);
        output.clear();
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::MidiBuffer midi;
            for (const auto& note : phrase)
            {
                if (note.start >= position && note.start < position + count)
                    midi.addEvent (juce::MidiMessage::noteOn (1, note.number, note.velocity), note.start - position);
                const int end = note.start + note.length;
                if (end >= position && end < position + count)
                    midi.addEvent (juce::MidiMessage::noteOff (1, note.number), end - position);
            }
            if (96000 >= position && 96000 < position + count)
            {
                midi.addEvent (juce::MidiMessage::controllerEvent (1, 2, 108), 96000 - position);
                midi.addEvent (juce::MidiMessage::channelPressureChange (1, 78), 96000 - position);
            }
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
        double square = 0.0, sum = 0.0;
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
        if (! stream) return false;
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24));
        if (! writer || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())) return false;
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
        argc > 1 && ! all ? argv[1] : "build/auditions/breath-engine/breath-engine-showcase.wav");
    outputFile.getParentDirectory().createDirectory();
    dishsoap::BreathEngineProcessor names;
    if (all)
    {
        bool valid = true;
        float quietest = 100.0f, loudest = -100.0f;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto metrics = measure (renderProgram (program));
            const float rms = juce::Decibels::gainToDecibels (metrics.rms);
            quietest = std::min (quietest, rms);
            loudest = std::max (loudest, rms);
            std::cout << program << '\t' << names.getProgramName (program) << "\tpeak="
                      << juce::Decibels::gainToDecibels (metrics.peak) << "\trms=" << rms
                      << "\tdc=" << metrics.dc << '\n';
            valid &= metrics.finite && metrics.peak <= 1.0001f && metrics.rms > 1.0e-5f
                  && std::abs (metrics.dc) < .01;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n";
        return valid ? 0 : 4;
    }
    constexpr std::array<int, 10> programs {1,4,7,10,13,16,19,22,27,31};
    juce::AudioBuffer<float> showcase (2, (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    int destination = 0;
    for (int program : programs)
    {
        auto audio = renderProgram (program);
        const auto metrics = measure (audio);
        for (int channel = 0; channel < 2; ++channel)
        {
            audio.applyGainRamp (channel, 0, 240, 0.0f, 1.0f);
            audio.applyGainRamp (channel, sectionSamples - 1200, 1200, 1.0f, 0.0f);
            showcase.copyFrom (channel, destination, audio, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s " << names.getProgramName (program) << " RMS "
                  << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n";
        destination += sectionSamples + gapSamples;
    }
    const auto metrics = measure (showcase);
    if (! metrics.finite || ! writeWav (outputFile, showcase)) return 3;
    std::cout << "Wrote " << outputFile.getFullPathName() << "\nPeak "
              << juce::Decibels::gainToDecibels (metrics.peak) << " dBFS, RMS "
              << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak <= 1.0001f ? 0 : 4;
}
