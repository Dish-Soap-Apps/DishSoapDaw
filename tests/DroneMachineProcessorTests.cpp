#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/dronemachine/DroneMachine.h"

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

void setValue (DroneMachineProcessor& processor, const juce::String& id, float value)
{
    auto* parameter = processor.getState().getParameter (id);
    REQUIRE (parameter != nullptr);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
}
Render render (DroneMachineProcessor& processor, int totalSamples, int blockSize,
               const std::vector<Event>& events = {}, int channels = 2)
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
                result.finite &= std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                result.energy += (double) value * value;
                (channel == 0 ? result.left : result.right)[(size_t) (position + sample)] = value;
            }
    }
    return result;
}

double difference (const std::vector<float>& a, const std::vector<float>& b)
{
    double result = 0;
    for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
    {
        const double delta = (double) a[i] - b[i];
        result += delta * delta;
    }
    return result;
}

std::vector<Event> anchorPhrase()
{
    return {
        { 37, juce::MidiMessage::noteOn (1, 45, .8f) },
        { 5103, juce::MidiMessage::noteOn (1, 57, .75f) },
        { 13019, juce::MidiMessage::pitchWheel (1, 10300) },
        { 19007, juce::MidiMessage::controllerEvent (1, 1, 96) },
        { 25013, juce::MidiMessage::channelPressureChange (1, 88) },
        { 33011, juce::MidiMessage::noteOff (1, 57) },
        { 41009, juce::MidiMessage::noteOff (1, 45) }
    };
}
}

TEST_CASE ("Drone Machine supports mono stereo and hands-off generation")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    setValue (processor, "playMode", 1);   // hands-off generation is the "Always" mode
    processor.prepareToPlay (sampleRate, 128);
    const auto result = render (processor, 24000, 128, {}, 1);
    CHECK (result.finite);
    CHECK (result.energy > .001);
    CHECK (result.peak <= 1.0001f);
}

TEST_CASE ("Every Drone Machine program sustains finite bounded sound")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init - Listening Post");
    CHECK (names.getProgramName (31) == "Last Signal");
    std::vector<juce::String> seen;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        CHECK (std::find (seen.begin(), seen.end(), names.getProgramName (program)) == seen.end());
        seen.push_back (names.getProgramName (program));
        DroneMachineProcessor processor;
        processor.setCurrentProgram (program);
        setValue (processor, "playMode", 1);
        processor.prepareToPlay (sampleRate, 257);
        const auto result = render (processor, 60000, 257);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-7);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("All four latched engines are independent signal sources")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    std::array<std::vector<float>, 4> outputs;
    for (int active = 0; active < 4; ++active)
    {
        DroneMachineProcessor processor;
        setValue (processor, "space", 0);
        setValue (processor, "crossFeedback", 0);
        setValue (processor, "playMode", 1);
        for (int engine = 0; engine < 4; ++engine)
        {
            const auto prefix = "engine" + juce::String (engine + 1);
            setValue (processor, prefix + "On", engine == active ? 1.0f : 0.0f);
            setValue (processor, prefix + "Texture", (float) active);
            setValue (processor, prefix + "Tune", (float) active * 3.0f);
        }
        processor.prepareToPlay (sampleRate, 128);
        outputs[(size_t) active] = render (processor, 18000, 128).left;
    }
    for (int engine = 1; engine < 4; ++engine)
        CHECK (difference (outputs[0], outputs[(size_t) engine]) > .001);
}

TEST_CASE ("Tuning grids quantize intervals while free tuning remains continuous")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto make = [] (int tuningScale, float tune)
    {
        DroneMachineProcessor processor;
        for (int engine = 1; engine < 4; ++engine)
            setValue (processor, "engine" + juce::String (engine + 1) + "On", 0);
        setValue (processor, "engine1Texture", 0);
        setValue (processor, "engine1Tune", tune);
        setValue (processor, "engine1Fine", 0);
        setValue (processor, "scale", (float) tuningScale);
        setValue (processor, "motionDepth", 0);
        setValue (processor, "space", 0);
        setValue (processor, "playMode", 1);   // compares the free-running tone
        processor.prepareToPlay (sampleRate, 64);
        return render (processor, 16000, 64).left;
    };
    const auto free = make (0, .43f);
    const auto chromatic = make (1, .43f);
    const auto roundedRoot = make (1, 0);
    CHECK (difference (free, chromatic) > .001);
    CHECK (difference (chromatic, roundedRoot) == Approx (0).margin (1.0e-9));
}

TEST_CASE ("MIDI anchor priorities hold and return correctly")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (int mode = 0; mode < 3; ++mode)
    {
        DroneMachineProcessor processor;
        setValue (processor, "anchorMode", (float) mode);
        setValue (processor, "anchorGlide", .002f);
        setValue (processor, "anchorHold", 0);
        processor.prepareToPlay (sampleRate, 128);
        render (processor, 8000, 128, {
            { 0, juce::MidiMessage::noteOn (1, 60, .8f) },
            { 100, juce::MidiMessage::noteOn (1, 43, .8f) },
            { 200, juce::MidiMessage::noteOn (1, 67, .8f) } });
        INFO (mode);
        CHECK (processor.uiAnchorNote.load() == (mode == 0 ? 67 : mode == 1 ? 43 : 67));
        render (processor, 8000, 128, {
            { 0, juce::MidiMessage::noteOff (1, 43) },
            { 1, juce::MidiMessage::noteOff (1, 60) },
            { 2, juce::MidiMessage::noteOff (1, 67) } });
        CHECK (processor.uiAnchorNote.load() == 48);
    }
    DroneMachineProcessor held;
    setValue (held, "anchorGlide", .002f);
    setValue (held, "anchorHold", 1);
    held.prepareToPlay (sampleRate, 128);
    render (held, 12000, 128, {
        { 0, juce::MidiMessage::noteOn (1, 61, .8f) },
        { 3000, juce::MidiMessage::noteOff (1, 61) } });
    CHECK (held.uiAnchorNote.load() == 61);
}

TEST_CASE ("Pitch pressure and mod wheel alter the continuous instrument")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto make = [] (bool expressive)
    {
        DroneMachineProcessor processor;
        processor.setCurrentProgram (21);
        processor.prepareToPlay (sampleRate, 128);
        return render (processor, 48000, 128, expressive ? anchorPhrase() : std::vector<Event> {}).left;
    };
    CHECK (difference (make (false), make (true)) > .01);
}

TEST_CASE ("Emergency silence empties feedback and restarts without a hidden tail")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor processor;
    setValue (processor, "crossFeedback", .92f);
    setValue (processor, "space", 1);
    setValue (processor, "diffusion", .95f);
    setValue (processor, "playMode", 1);
    processor.prepareToPlay (sampleRate, 128);
    CHECK (render (processor, 24000, 128).energy > .001);
    setValue (processor, "silence", 1);
    const auto muted = render (processor, 12000, 128);
    double finalEnergy = 0;
    for (int sample = 10000; sample < 12000; ++sample)
        finalEnergy += (double) muted.left[(size_t) sample] * muted.left[(size_t) sample]
                     + (double) muted.right[(size_t) sample] * muted.right[(size_t) sample];
    CHECK (finalEnergy < 1.0e-10);
    for (int engine = 0; engine < 4; ++engine)
        setValue (processor, "engine" + juce::String (engine + 1) + "On", 0);
    render (processor, 6000, 128);
    setValue (processor, "silence", 0);
    const auto restarted = render (processor, 6000, 128);
    CHECK (restarted.energy < 1.0e-8);
}

TEST_CASE ("Drone rendering is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor small, large;
    small.setCurrentProgram (29);
    large.setCurrentProgram (29);
    small.prepareToPlay (sampleRate, 64);
    large.prepareToPlay (sampleRate, 511);
    const auto a = render (small, 96000, 64, anchorPhrase());
    const auto b = render (large, 96000, 511, anchorPhrase());
    float maximumDifference = 0;
    for (size_t sample = 0; sample < a.left.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (a.left[sample] - b.left[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Drone Machine recalls all fifty controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor source;
    std::vector<std::pair<juce::String, float>> values;
    for (int engine = 0; engine < 4; ++engine)
    {
        const auto prefix = "engine" + juce::String (engine + 1);
        values.push_back ({ prefix + "On", engine % 2 ? 0.0f : 1.0f });
        values.push_back ({ prefix + "Texture", (float) ((engine + 2) % 6) });
        values.push_back ({ prefix + "Tune", -15.0f + (float) engine * 8.0f });
        values.push_back ({ prefix + "Fine", -21.0f + (float) engine * 13.0f });
        values.push_back ({ prefix + "Level", .21f + (float) engine * .17f });
        values.push_back ({ prefix + "Motion", -.72f + (float) engine * .43f });
        values.push_back ({ prefix + "Ratio", (float) (engine + 4) });
        values.push_back ({ prefix + "Cross", .18f + (float) engine * .19f });
    }
    const std::array<std::pair<const char*, float>, 18> globals {{
        { "baseNote", 53 }, { "anchorMode", 2 }, { "anchorHold", 0 }, { "anchorGlide", 2.345f },
        { "scale", 4 }, { "motionRate", .321f }, { "motionSync", 1 }, { "motionDepth", .654f },
        { "crossFeedback", .713f }, { "colour", 4321 }, { "resonance", .678f }, { "drive", .567f },
        { "orbit", 1.234f }, { "space", .456f }, { "diffusion", .789f }, { "output", -7.6f },
        { "silence", 1 }, { "playMode", 1 }
    }};
    for (const auto& value : globals)
        values.push_back ({ value.first, value.second });
    for (const auto& value : values)
        setValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    DroneMachineProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Maximum feedback remains finite during dense MIDI at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        DroneMachineProcessor processor;
        processor.setCurrentProgram (31);
        setValue (processor, "crossFeedback", .92f);
        setValue (processor, "diffusion", .95f);
        setValue (processor, "resonance", .92f);
        processor.prepareToPlay (rate, 257);
        std::vector<Event> events;
        const int total = (int) (rate * .8);
        for (int sample = 0, note = 30; sample < total; sample += 83, note = 30 + (note + 11) % 60)
        {
            events.push_back ({ sample, juce::MidiMessage::noteOn (1, note, 1.0f) });
            if (sample + 47 < total)
                events.push_back ({ sample + 47, juce::MidiMessage::noteOff (1, note) });
        }
        const auto result = render (processor, total, 257, events);
        INFO (rate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
    }
}
#include "PluginPreview.h"
TEST_CASE ("Drone free-running policy editor preview", "[.drone-preview]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DroneMachineProcessor processor;
    processor.prepareToPlay (48000, 128);
    savePluginPreview (processor, "drone-free-running");
}

namespace
{
    double energyBetween (const Render& r, int from, int to)
    {
        double e = 0.0;
        for (int i = from; i < to && i < (int) r.left.size(); ++i)
            e += (double) r.left[(size_t) i] * r.left[(size_t) i] + (double) r.right[(size_t) i] * r.right[(size_t) i];
        return e;
    }
}

TEST_CASE ("By default the drone waits for a note, sustains while held and fades out")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor processor;   // Play: while notes are held (default)
    processor.prepareToPlay (sampleRate, 128);
    CHECK (render (processor, 12000, 128).energy == 0.0);   // inserted, no notes: silence

    const int noteOff = (int) (2.0 * sampleRate);
    const int total = (int) (10.0 * sampleRate);
    const auto played = render (processor, total, 128,
        { { 0, juce::MidiMessage::noteOn (1, 48, .8f) }, { noteOff, juce::MidiMessage::noteOff (1, 48) } });
    CHECK (energyBetween (played, (int) (1.0 * sampleRate), noteOff) > .001);              // sounding
    CHECK (energyBetween (played, total - (int) (0.5 * sampleRate), total) < 1.0e-8);      // gone
}

TEST_CASE ("The sustain pedal keeps the drone sounding after the key is released")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor processor;
    processor.prepareToPlay (sampleRate, 128);
    const int keyUp = (int) (0.5 * sampleRate), pedalUp = (int) (4.0 * sampleRate);
    const int total = (int) (12.0 * sampleRate);
    const auto played = render (processor, total, 128,
        { { 0, juce::MidiMessage::controllerEvent (1, 64, 127) },
          { 10, juce::MidiMessage::noteOn (1, 52, .8f) },
          { keyUp, juce::MidiMessage::noteOff (1, 52) },
          { pedalUp, juce::MidiMessage::controllerEvent (1, 64, 0) } });
    CHECK (energyBetween (played, (int) (3.0 * sampleRate), pedalUp) > .001);              // still held
    CHECK (energyBetween (played, total - (int) (0.5 * sampleRate), total) < 1.0e-8);
}

TEST_CASE ("Projects saved before the Play setting keep their free-running drone")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    DroneMachineProcessor source;
    juce::MemoryBlock saved;
    source.getStateInformation (saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
    REQUIRE (xml != nullptr);
    for (auto* child : xml->getChildIterator())
        if (child->getStringAttribute ("id") == "playMode")
        {
            xml->removeChildElement (child, true);
            break;
        }
    juce::MemoryBlock older;
    juce::AudioProcessor::copyXmlToBinary (*xml, older);

    DroneMachineProcessor restored;
    restored.setStateInformation (older.getData(), (int) older.getSize());
    CHECK (restored.getState().getRawParameterValue ("playMode")->load() == Approx (1.0f));
    restored.prepareToPlay (sampleRate, 128);
    CHECK (render (restored, 12000, 128).energy > .001);   // sounds without notes, as before
}
