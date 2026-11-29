#include "effects/resonator/Resonator.h"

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

    struct Metrics { bool finite = true; float peak = 0.0f, rms = 0.0f; double dc = 0.0; };

    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float> source (2, sectionSamples);
        std::uint32_t random = 0x4d4f4441u;
        constexpr std::array<float, 4> fundamentals { 82.41f, 110.0f, 146.83f, 98.0f };
        for (int sample = 0; sample < sectionSamples; ++sample)
        {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = (float) (random & 0x00ffffffu) / 8388608.0f - 1.0f;
            const double time = (double) sample / sampleRate;
            const float fundamental = fundamentals[(size_t) (((int) (time * 2.0)) % 4)];
            const float envelope = (float) std::exp (-std::fmod (time, 0.5) * 4.6);
            float harmonic = 0.0f;
            for (int partial = 1; partial <= 6; ++partial)
                harmonic += (0.09f / (float) partial) * (float) std::sin (
                    juce::MathConstants<double>::twoPi * fundamental * partial * time);
            const double tick = std::fmod (time, 0.25);
            const float strike = (float) std::exp (-tick * 55.0)
                * (noise * 0.065f + 0.026f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 2100.0 * time));
            const float air = noise * 0.008f;
            source.setSample (0, sample, harmonic * envelope + strike + air);
            source.setSample (1, sample, harmonic * envelope * 0.84f + strike * 0.76f - air);
        }
        return source;
    }

    juce::AudioBuffer<float> renderProgram (const juce::AudioBuffer<float>& source,
                                             int program, bool midiPerformance)
    {
        dishsoap::ResonatorProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> rendered (2, sectionSamples);
        constexpr std::array<int, 8> notes { 45, 52, 57, 48, 55, 60, 50, 57 };
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, source, channel, position, count);
            juce::MidiBuffer midi;
            if (midiPerformance)
            {
                for (int step = 0; step < 8; ++step)
                {
                    const int on = step * (int) (0.75 * sampleRate);
                    const int off = on + (int) (0.54 * sampleRate);
                    if (on >= position && on < position + count)
                    {
                        midi.addEvent (juce::MidiMessage::noteOn (1, notes[(size_t) step], (juce::uint8) 112), on - position);
                        midi.addEvent (juce::MidiMessage::noteOn (1, notes[(size_t) step] + 7, (juce::uint8) 88), on - position);
                    }
                    if (off >= position && off < position + count)
                    {
                        midi.addEvent (juce::MidiMessage::noteOff (1, notes[(size_t) step]), off - position);
                        midi.addEvent (juce::MidiMessage::noteOff (1, notes[(size_t) step] + 7), off - position);
                    }
                }
            }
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
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
            .withNumChannels (2).withBitsPerSample (24));
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())) return false;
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
              "build/auditions/resonator/resonator-showcase.wav");
    output.getParentDirectory().createDirectory();
    const auto source = makeSource();
    dishsoap::ResonatorProcessor names;

    if (allPresets)
    {
        bool valid = true;
        float quietestRmsDb = 100.0f;
        float loudestRmsDb = -100.0f;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto rendered = renderProgram (source, program, false);
            const auto metrics = measure (rendered);
            const float rmsDb = juce::Decibels::gainToDecibels (metrics.rms);
            quietestRmsDb = std::min (quietestRmsDb, rmsDb);
            loudestRmsDb = std::max (loudestRmsDb, rmsDb);
            std::cout << program << '\t' << names.getProgramName (program)
                      << "\tpeak=" << juce::Decibels::gainToDecibels (metrics.peak)
                      << "\trms=" << rmsDb
                      << "\tdc=" << metrics.dc << '\n';
            valid = valid && metrics.finite && metrics.peak > 0.001f
                && metrics.peak <= 1.0001f && metrics.rms > 1.0e-5f && std::abs (metrics.dc) < 0.01;
        }
        std::cout << "Factory RMS spread=" << loudestRmsDb - quietestRmsDb << " dB\n";
        valid = valid && loudestRmsDb - quietestRmsDb < 4.25f;
        return valid ? 0 : 4;
    }

    constexpr std::array<int, 8> programs { 1, 5, 10, 14, 16, 18, 20, 22 };
    juce::AudioBuffer<float> showcase (2, sectionSamples + (int) programs.size() * (sectionSamples + gapSamples));
    showcase.clear();
    for (int channel = 0; channel < 2; ++channel)
        showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);
    std::cout << "0s  Dry source\n";
    int destination = sectionSamples + gapSamples;
    for (size_t index = 0; index < programs.size(); ++index)
    {
        const int program = programs[index];
        auto section = renderProgram (source, program, index >= 4);
        const auto metrics = measure (section);
        for (int channel = 0; channel < 2; ++channel)
        {
            section.applyGainRamp (channel, 0, 240, 0.0f, 1.0f);
            section.applyGainRamp (channel, sectionSamples - 1200, 1200, 1.0f, 0.0f);
            showcase.copyFrom (channel, destination, section, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s  " << names.getProgramName (program)
                  << (index >= 4 ? " [MIDI]" : " [IDLE]")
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
    return metrics.peak > 0.001f && metrics.peak <= 1.0001f && std::abs (metrics.dc) < 0.01 ? 0 : 4;
}
