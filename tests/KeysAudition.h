#pragma once

// The Dish Soap Keys production audition phrase, chosen by program role. The
// factory bank's Output values are calibrated on it (KeysAuditionRender
// --all-presets) and KeysProcessorTests checks them against it.

#include "instruments/keys/Keys.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace keysaudition
{
    struct TimedMidi
    {
        int sample = 0;
        juce::MidiMessage message;
    };

    inline void addNote (std::vector<TimedMidi>& events, double sampleRate, double startSeconds,
                         double lengthSeconds, int note, int velocity)
    {
        const int start = (int) std::round (startSeconds * sampleRate);
        const int end = (int) std::round ((startSeconds + lengthSeconds) * sampleRate);
        events.push_back ({ start, juce::MidiMessage::noteOn (1, note, (juce::uint8) velocity) });
        events.push_back ({ end, juce::MidiMessage::noteOff (1, note) });
    }

    inline void addChord (std::vector<TimedMidi>& events, double sampleRate, double start,
                          double length, std::initializer_list<int> notes, int velocity)
    {
        for (const int note : notes)
            addNote (events, sampleRate, start, length, note, velocity);
    }

    // Organ chords, an FM bass line, a mallet/bell melody or EP chords.
    inline std::vector<TimedMidi> makePerformance (int program, double sampleRate)
    {
        std::vector<TimedMidi> events;
        if (program >= 12)
        {
            addChord (events, sampleRate, 0.15, 1.05, { 48, 55, 60, 63, 67 }, 105);
            addChord (events, sampleRate, 1.25, 1.05, { 53, 57, 60, 65, 69 }, 100);
            addChord (events, sampleRate, 2.35, 0.55, { 55, 59, 62, 65, 69 }, 112);
            addChord (events, sampleRate, 3.00, 1.05, { 48, 55, 60, 64, 67, 72 }, 108);
        }
        else if (program >= 9)
        {
            constexpr std::array<int, 12> notes { 36, 36, 43, 39, 41, 43, 46, 43, 36, 39, 41, 34 };
            for (int i = 0; i < (int) notes.size(); ++i)
                addNote (events, sampleRate, 0.18 + i * 0.34, 0.25, notes[(size_t) i], 94 + (i % 4) * 6);
        }
        else if (program >= 5)
        {
            constexpr std::array<int, 14> notes { 60, 67, 64, 72, 69, 76, 72,
                                                   64, 71, 67, 74, 71, 79, 76 };
            for (int i = 0; i < (int) notes.size(); ++i)
                addNote (events, sampleRate, 0.12 + i * 0.29, 0.22, notes[(size_t) i], 76 + (i % 5) * 9);
        }
        else
        {
            addChord (events, sampleRate, 0.15, 0.82, { 48, 55, 60, 64, 67 }, 78);
            addChord (events, sampleRate, 1.08, 0.82, { 45, 52, 57, 60, 64 }, 98);
            addChord (events, sampleRate, 2.02, 0.82, { 53, 60, 65, 69, 72 }, 114);
            addChord (events, sampleRate, 2.96, 1.05, { 43, 50, 55, 59, 64 }, 103);
        }
        std::stable_sort (events.begin(), events.end(), [] (const auto& a, const auto& b)
        {
            if (a.sample != b.sample) return a.sample < b.sample;
            return a.message.isNoteOff() && b.message.isNoteOn();
        });
        return events;
    }

    // Five seconds of a factory program playing its phrase.
    inline juce::AudioBuffer<float> renderProgram (int program, double sampleRate = 48000.0,
                                                   int blockSize = 128)
    {
        const int sectionSamples = 5 * (int) sampleRate;
        dishsoap::KeysProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);
        const auto events = makePerformance (program, sampleRate);
        size_t eventIndex = 0;
        juce::AudioBuffer<float> result (2, sectionSamples);
        result.clear();

        for (int position = 0; position < sectionSamples; position += blockSize)
        {
            const int count = std::min (blockSize, sectionSamples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            while (eventIndex < events.size() && events[eventIndex].sample < position + count)
            {
                if (events[eventIndex].sample >= position)
                    midi.addEvent (events[eventIndex].message, events[eventIndex].sample - position);
                ++eventIndex;
            }
            processor.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                result.copyFrom (channel, position, block, channel, 0, count);
        }
        return result;
    }

    // RMS over both channels, in dBFS.
    inline float rmsDb (const juce::AudioBuffer<float>& audio)
    {
        double sumSquares = 0.0;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const double value = audio.getSample (channel, sample);
                sumSquares += value * value;
            }
        const double rms = std::sqrt (sumSquares / (double) (audio.getNumChannels() * audio.getNumSamples()));
        return juce::Decibels::gainToDecibels ((float) rms);
    }
}
