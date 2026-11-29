#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/soapbubbles/SoapBubbles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
constexpr double sampleRate = 48000.0;
struct Event { int sample; juce::MidiMessage message; };
struct Render
{
    std::vector<float> left, right;
    bool finite = true;
    float peak = 0;
    double energy = 0;
};

void setValue (SoapBubblesProcessor& processor, const juce::String& id, float value)
{
    auto* parameter = processor.getState().getParameter (id);
    REQUIRE (parameter != nullptr);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
}

Render render (SoapBubblesProcessor& processor, int totalSamples, int blockSize,
               const std::vector<Event>& events, int channels = 2)
{
    Render result;
    result.left.resize ((size_t) totalSamples);
    result.right.resize ((size_t) totalSamples);
    for (int position = 0; position < totalSamples; position += blockSize)
    {
        const int count = std::min (blockSize, totalSamples - position);
        juce::MidiBuffer midi;
        for (const auto& event : events)
            if (event.sample >= position && event.sample < position + count)
                midi.addEvent (event.message, event.sample - position);
        juce::AudioBuffer<float> audio (channels, count);
        audio.clear();
        processor.processBlock (audio, midi);
        for (int sample = 0; sample < count; ++sample)
            for (int channel = 0; channel < channels; ++channel)
            {
                const float value = audio.getSample (channel, sample);
                result.finite = result.finite && std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                result.energy += (double) value * value;
                (channel == 0 ? result.left : result.right)[(size_t) (position + sample)] = value;
            }
    }
    return result;
}

std::vector<Event> chordPhrase()
{
    return {
        { 0, juce::MidiMessage::noteOn (1, 48, .78f) },
        { 73, juce::MidiMessage::noteOn (1, 55, .71f) },
        { 149, juce::MidiMessage::noteOn (1, 60, .68f) },
        { 211, juce::MidiMessage::noteOn (1, 64, .64f) },
        { 31000, juce::MidiMessage::pitchWheel (1, 10000) },
        { 39000, juce::MidiMessage::controllerEvent (1, 74, 110) },
        { 52000, juce::MidiMessage::channelPressureChange (1, 96) },
        { 70000, juce::MidiMessage::noteOff (1, 48) },
        { 70113, juce::MidiMessage::noteOff (1, 55) },
        { 70227, juce::MidiMessage::noteOff (1, 60) },
        { 70319, juce::MidiMessage::noteOff (1, 64) }
    };
}

double difference (const std::vector<float>& a, const std::vector<float>& b)
{
    double sum = 0;
    for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
    {
        const double delta = (double) a[i] - b[i];
        sum += delta * delta;
    }
    return sum;
}
}

TEST_CASE ("Soap Bubbles accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    processor.prepareToPlay (sampleRate, 128);
    const auto monoRender = render (processor, 12000, 128,
        { { 0, juce::MidiMessage::noteOn (1, 60, .8f) } }, 1);
    CHECK (monoRender.finite);
    CHECK (monoRender.energy > 1.0e-8);
}

TEST_CASE ("Every Soap Bubbles program is distinct audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init - Gentle Orbit");
    CHECK (names.getProgramName (31) == "Eventide Bubbles");
    std::vector<juce::String> programNames;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        CHECK (std::find (programNames.begin(), programNames.end(), names.getProgramName (program))
               == programNames.end());
        programNames.push_back (names.getProgramName (program));
        SoapBubblesProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257);
        const auto result = render (processor, 60000, 257,
            { { 0, juce::MidiMessage::noteOn (1, 52, .8f) },
              { 48000, juce::MidiMessage::noteOff (1, 52) } });
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-8);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("The four layers and continuous waveform morphs are genuinely audible")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    std::array<std::vector<float>, 4> outputs;
    for (int activeLayer = 0; activeLayer < 4; ++activeLayer)
    {
        SoapBubblesProcessor processor;
        setValue (processor, "attack", .002f);
        setValue (processor, "space", 0);
        setValue (processor, "reverb", 0);
        for (int layer = 0; layer < 4; ++layer)
            setValue (processor, "layer" + juce::String (layer + 1) + "Level", layer == activeLayer ? .8f : 0);
        setValue (processor, "layer" + juce::String (activeLayer + 1) + "Morph", (float) activeLayer * .79f);
        processor.prepareToPlay (sampleRate, 128);
        outputs[(size_t) activeLayer] = render (processor, 18000, 128,
            { { 0, juce::MidiMessage::noteOn (1, 57, .9f) } }).left;
    }
    for (int layer = 1; layer < 4; ++layer)
        CHECK (difference (outputs[0], outputs[(size_t) layer]) > .001);
}

TEST_CASE ("Motion drift and filter movement change sustained pads")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto make = [] (float drift, float motion)
    {
        SoapBubblesProcessor processor;
        setValue (processor, "attack", .01f);
        setValue (processor, "drift", drift);
        setValue (processor, "filterMotion", motion);
        setValue (processor, "motionRate", 1.2f);
        setValue (processor, "space", 0);
        processor.prepareToPlay (sampleRate, 128);
        return render (processor, 36000, 128,
            { { 0, juce::MidiMessage::noteOn (1, 52, .8f) } }).left;
    };
    const auto still = make (0, 0);
    const auto moving = make (1, 1);
    CHECK (difference (still, moving) > .001);
}

TEST_CASE ("Pressure timbre pitch bend and mod wheel reach the voice engine")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto make = [] (bool expressive)
    {
        SoapBubblesProcessor processor;
        setValue (processor, "attack", .002f);
        setValue (processor, "space", 0);
        processor.prepareToPlay (sampleRate, 128);
        std::vector<Event> events { { 0, juce::MidiMessage::noteOn (3, 60, .8f) } };
        if (expressive)
        {
            events.push_back ({ 5000, juce::MidiMessage::pitchWheel (3, 12288) });
            events.push_back ({ 7000, juce::MidiMessage::controllerEvent (3, 74, 127) });
            events.push_back ({ 9000, juce::MidiMessage::channelPressureChange (3, 127) });
            events.push_back ({ 11000, juce::MidiMessage::controllerEvent (3, 1, 127) });
        }
        return render (processor, 24000, 128, events).left;
    };
    CHECK (difference (make (false), make (true)) > .002);
}

TEST_CASE ("Sustain holds notes and panic releases the complete pad")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor processor;
    setValue (processor, "attack", .002f);
    setValue (processor, "release", .05f);
    processor.prepareToPlay (sampleRate, 128);
    render (processor, 12000, 128, {
        { 0, juce::MidiMessage::noteOn (1, 60, .8f) },
        { 2000, juce::MidiMessage::controllerEvent (1, 64, 127) },
        { 4000, juce::MidiMessage::noteOff (1, 60) } });
    CHECK (processor.uiActiveVoices.load() >= 1);
    render (processor, 18000, 128, { { 0, juce::MidiMessage::allSoundOff (1) } });
    CHECK (processor.uiActiveVoices.load() == 0);
}

TEST_CASE ("Voice stealing stays deterministic and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor first, second;
    first.setCurrentProgram (18);
    second.setCurrentProgram (18);
    first.prepareToPlay (sampleRate, 127);
    second.prepareToPlay (sampleRate, 127);
    std::vector<Event> events;
    for (int note = 36; note < 60; ++note)
        events.push_back ({ (note - 36) * 31, juce::MidiMessage::noteOn (1, note, .75f) });
    const auto a = render (first, 24000, 127, events);
    const auto b = render (second, 24000, 127, events);
    CHECK (a.finite);
    CHECK (a.peak <= 1.0001f);
    CHECK (first.uiActiveVoices.load() == 12);
    CHECK (difference (a.left, b.left) == Approx (0).margin (0));
}

TEST_CASE ("Soap Bubbles rendering is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor small, large;
    small.setCurrentProgram (25);
    large.setCurrentProgram (25);
    small.prepareToPlay (sampleRate, 64);
    large.prepareToPlay (sampleRate, 511);
    const auto a = render (small, 96000, 64, chordPhrase());
    const auto b = render (large, 96000, 511, chordPhrase());
    float maximumDifference = 0;
    for (size_t sample = 0; sample < a.left.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (a.left[sample] - b.left[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Soap Bubbles recalls every control")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    SoapBubblesProcessor source;
    std::vector<std::pair<juce::String, float>> values;
    for (int layer = 0; layer < 4; ++layer)
    {
        const auto prefix = "layer" + juce::String (layer + 1);
        values.push_back ({ prefix + "Morph", .31f + (float) layer * .63f });
        values.push_back ({ prefix + "Level", .22f + (float) layer * .17f });
        values.push_back ({ prefix + "Octave", (float) layer });
        values.push_back ({ prefix + "Detune", -17.0f + (float) layer * 10.0f });
        values.push_back ({ prefix + "Motion", -.7f + (float) layer * .42f });
    }
    const std::array<std::pair<const char*, float>, 17> globals {{
        { "attack", .123f }, { "decay", 2.345f }, { "sustain", .543f }, { "release", 6.789f },
        { "cutoff", 3456 }, { "resonance", .654f }, { "filterMotion", -.321f },
        { "motionRate", .432f }, { "motionSync", 3 }, { "bloom", .234f }, { "drift", .345f },
        { "shimmer", .456f }, { "space", .567f }, { "width", 1.123f },
        { "diffusion", .678f }, { "reverb", .789f }, { "output", -8.7f }
    }};
    for (const auto& value : globals)
        values.push_back ({ value.first, value.second });
    for (const auto& value : values)
        setValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    SoapBubblesProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Soap Bubbles survives dense MIDI at production sample rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        SoapBubblesProcessor processor;
        processor.setCurrentProgram (31);
        processor.prepareToPlay (rate, 257);
        std::vector<Event> events;
        const int total = (int) (rate * .7);
        for (int sample = 0, note = 30; sample < total; sample += 79, note = 30 + (note + 7) % 64)
        {
            events.push_back ({ sample, juce::MidiMessage::noteOn (1 + (note % 4), note, 1.0f) });
            if (sample + 47 < total)
                events.push_back ({ sample + 47, juce::MidiMessage::noteOff (1 + (note % 4), note) });
        }
        const auto result = render (processor, total, 257, events);
        INFO (rate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("SoapBubbles hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    SoapBubblesProcessor processor;
    checkHardMidiPanic (processor);
}
