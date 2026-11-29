#include "effects/springtank/SpringTank.h"
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate = 48000.0; constexpr int blockSize = 128;
    constexpr int sectionSamples = 5 * (int) sampleRate, gapSamples = (int) (.25 * sampleRate);
    struct Metrics { bool finite = true; float peak = 0, rms = 0; double dc = 0; };

    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float> audio (2, sectionSamples); std::uint32_t random = 0x5350524eu;
        for (int sample = 0; sample < sectionSamples; ++sample)
        {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = (float) (random & 0xffffu) / 32768.0f - 1.0f;
            const double time = sample / sampleRate, beat = std::fmod (time, .5);
            const float snare = beat < .045 ? noise * .18f * (float) std::exp (-beat * 72.0) : 0.0f;
            const float guitar = .075f * (float) std::sin (juce::MathConstants<double>::twoPi * 147.0 * time)
                + .038f * (float) std::sin (juce::MathConstants<double>::twoPi * 294.0 * time)
                + .021f * (float) std::sin (juce::MathConstants<double>::twoPi * 882.0 * time);
            const float value = guitar * (.62f + .38f * (float) std::exp (-beat * 9.0)) + snare;
            audio.setSample (0, sample, value); audio.setSample (1, sample, value * .86f);
        }
        return audio;
    }

    juce::AudioBuffer<float> renderProgram (const juce::AudioBuffer<float>& source, int program)
    {
        dishsoap::SpringTankProcessor processor; processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        if (program == 21) processor.triggerPhysicalKick();
        juce::AudioBuffer<float> output (2, sectionSamples); juce::MidiBuffer midi;
        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position); juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel) block.copyFrom (channel, 0, source, channel, position, count);
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel) output.copyFrom (channel, position, block, channel, 0, count);
        }
        return output;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio)
    {
        Metrics result; double square = 0, sum = 0;
        const double count = (double) audio.getNumChannels() * audio.getNumSamples();
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const float value = audio.getSample (channel, sample); result.finite &= std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value)); square += (double) value * value; sum += value;
            }
        result.rms = (float) std::sqrt (square / count); result.dc = sum / count; return result;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile(); std::unique_ptr<juce::OutputStream> stream (file.createOutputStream()); if (! stream) return false;
        juce::WavAudioFormat format; auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24));
        if (! writer || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())) return false;
        writer.reset(); stream.reset(); return true;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const bool all = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    const auto output = juce::File::getCurrentWorkingDirectory().getChildFile (
        argc > 1 && ! all ? argv[1] : "build/auditions/springtank/spring-tank-showcase.wav");
    output.getParentDirectory().createDirectory(); const auto source = makeSource(); dishsoap::SpringTankProcessor names;
    if (all)
    {
        bool valid = true; float quietest = 100, loudest = -100;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            auto audio = renderProgram (source, program); const auto metrics = measure (audio);
            const float rms = juce::Decibels::gainToDecibels (metrics.rms); quietest = std::min (quietest, rms); loudest = std::max (loudest, rms);
            std::cout << program << '\t' << names.getProgramName (program) << "\tpeak="
                      << juce::Decibels::gainToDecibels (metrics.peak) << "\trms=" << rms << "\tdc=" << metrics.dc << '\n';
            valid &= metrics.finite && metrics.peak <= 1.0001f && metrics.rms > 1.0e-5f && std::abs (metrics.dc) < .01;
        }
        std::cout << "Factory RMS spread=" << loudest - quietest << " dB\n"; return valid ? 0 : 4;
    }
    constexpr std::array<int, 8> programs { 1, 4, 5, 8, 11, 16, 21, 23 };
    juce::AudioBuffer<float> showcase (2, sectionSamples + (int) programs.size() * (sectionSamples + gapSamples)); showcase.clear();
    for (int channel = 0; channel < 2; ++channel) showcase.copyFrom (channel, 0, source, channel, 0, sectionSamples);
    std::cout << "0s Dry guitar and percussion source\n"; int destination = sectionSamples + gapSamples;
    for (int program : programs)
    {
        auto audio = renderProgram (source, program); const auto metrics = measure (audio);
        for (int channel = 0; channel < 2; ++channel)
        {
            audio.applyGainRamp (channel, 0, 240, 0, 1); audio.applyGainRamp (channel, sectionSamples - 1000, 1000, 1, 0);
            showcase.copyFrom (channel, destination, audio, channel, 0, sectionSamples);
        }
        std::cout << destination / sampleRate << "s " << names.getProgramName (program) << " RMS "
                  << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS\n"; destination += sectionSamples + gapSamples;
    }
    const auto metrics = measure (showcase); if (! metrics.finite || ! writeWav (output, showcase)) return 3;
    std::cout << "Wrote " << output.getFullPathName() << "\nPeak " << juce::Decibels::gainToDecibels (metrics.peak)
              << " dBFS, RMS " << juce::Decibels::gainToDecibels (metrics.rms) << " dBFS, DC " << metrics.dc << '\n';
    return metrics.peak <= 1.0001f ? 0 : 4;
}
