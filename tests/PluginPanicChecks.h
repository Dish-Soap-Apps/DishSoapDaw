#pragma once
#include <catch2/catch_test_macros.hpp>
#include <juce_audio_processors/juce_audio_processors.h>

// Exercise an event inside a callback, not just a silent buffer one second later.
template <typename Processor>
void checkHardMidiPanic (Processor& processor, int note = 60)
{
    processor.prepareToPlay (48000, 128);
    juce::AudioBuffer<float> audio (2, 128);
    juce::MidiBuffer midi;
    float before = 0;
    for (int block = 0; block < 80; ++block)
    {
        audio.clear(); midi.clear();
        if (block == 0)
        {
            midi.addEvent (juce::MidiMessage::noteOn (1, note, .85f), 0);
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
        }
        processor.processBlock (audio, midi);
        before = std::max (before, audio.getMagnitude (0, 128));
    }
    REQUIRE (before > 1e-6f);
    audio.clear(); midi.clear();
    midi.addEvent (juce::MidiMessage::allSoundOff (1), 37);
    midi.addEvent (juce::MidiMessage::noteOn (1, note, .85f), 97);
    processor.processBlock (audio, midi);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 37; i < 97; ++i)
            REQUIRE (std::abs (audio.getSample (ch, i)) < 1e-8f);
    float after = audio.getMagnitude (97, 31);
    for (int block = 0; block < 80; ++block)
    {
        audio.clear(); midi.clear(); processor.processBlock (audio, midi);
        after = std::max (after, audio.getMagnitude (0, 128));
    }
    REQUIRE (after > 1e-6f);
}
