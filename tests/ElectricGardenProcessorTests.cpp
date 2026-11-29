#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/electricgarden/ElectricGarden.h"

#include <algorithm>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double rate = 48000.0;
    struct Event { int sample; juce::MidiMessage message; };
    struct Result
    {
        std::vector<float> left, right;
        bool finite = true;
        float peak = 0.0f;
        double energy = 0.0;
    };

    void setParameter (ElectricGardenProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    Result render (ElectricGardenProcessor& processor, int total, int blockSize,
                   const std::vector<Event>& events = {})
    {
        Result result;
        result.left.resize ((size_t) total);
        result.right.resize ((size_t) total);
        for (int position = 0; position < total; position += blockSize)
        {
            const int count = std::min (blockSize, total - position);
            juce::MidiBuffer midi;
            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + count)
                    midi.addEvent (event.message, event.sample - position);
            juce::AudioBuffer<float> audio (2, count);
            audio.clear();
            processor.processBlock (audio, midi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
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

    std::vector<Event> phrase()
    {
        return {
            {0,juce::MidiMessage::noteOn(1,48,.76f)}, {0,juce::MidiMessage::noteOn(1,55,.70f)},
            {0,juce::MidiMessage::noteOn(1,60,.84f)}, {12000,juce::MidiMessage::noteOff(1,48)},
            {12000,juce::MidiMessage::noteOff(1,55)}, {12000,juce::MidiMessage::noteOff(1,60)},
            {16000,juce::MidiMessage::noteOn(1,52,.92f)}, {16000,juce::MidiMessage::noteOn(1,59,.82f)},
            {16000,juce::MidiMessage::noteOn(1,64,.88f)}, {36000,juce::MidiMessage::noteOff(1,52)},
            {36000,juce::MidiMessage::noteOff(1,59)}, {36000,juce::MidiMessage::noteOff(1,64)}
        };
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b)
    {
        double result = 0.0;
        for (size_t index = 0; index < a.size(); ++index)
        {
            const double delta = (double) a[index] - b[index];
            result += delta * delta;
        }
        return result;
    }
}

TEST_CASE ("Electric Garden accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ElectricGardenProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Electric Garden factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ElectricGardenProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init Garden");
    CHECK (names.getProgramName (31) == "Electric Dawn");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        ElectricGardenProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 257);
        const auto result = render (processor, 52000, 257, phrase());
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-7);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("Tine reed and clav mechanisms have distinct responses")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (int model)
    {
        ElectricGardenProcessor processor;
        setParameter (processor, "model", (float) model);
        setParameter (processor, "chorus", 0.0f);
        setParameter (processor, "room", 0.0f);
        setParameter (processor, "tremoloDepth", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 30000, 128,
                       {{0,juce::MidiMessage::noteOn(1,60,.86f)},
                        {18000,juce::MidiMessage::noteOff(1,60)}}).left;
    };
    const auto tine = make (0), reed = make (1), clav = make (2);
    CHECK (difference (tine, reed) > .001);
    CHECK (difference (tine, clav) > .001);
    CHECK (difference (reed, clav) > .001);
}

TEST_CASE ("Pickup geometry and hammer hardness alter the generated source")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (float pickup, float hardness)
    {
        ElectricGardenProcessor processor;
        setParameter (processor, "pickupPosition", pickup);
        setParameter (processor, "hardness", hardness);
        setParameter (processor, "room", 0.0f);
        setParameter (processor, "chorus", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 22000, 128,
                       {{0,juce::MidiMessage::noteOn(1,64,.9f)}}).left;
    };
    CHECK (difference (make (.18f, .2f), make (.76f, .2f)) > .001);
    CHECK (difference (make (.32f, .05f), make (.32f, .95f)) > .001);
}

TEST_CASE ("Sustain holds notes and panic releases the mechanism")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ElectricGardenProcessor processor;
    processor.prepareToPlay (rate, 128);
    render (processor, 12000, 128, {
        {0,juce::MidiMessage::noteOn(1,57,.8f)},
        {2000,juce::MidiMessage::controllerEvent(1,64,127)},
        {4000,juce::MidiMessage::noteOff(1,57)} });
    CHECK (processor.uiActiveVoices.load() == 1);
    render (processor, 72000, 128, {{0,juce::MidiMessage::allSoundOff(1)}});
    CHECK (processor.uiActiveVoices.load() == 0);
}

TEST_CASE ("Pressure timbre and mod wheel provide expressive control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (bool expression)
    {
        ElectricGardenProcessor processor;
        processor.prepareToPlay (rate, 128);
        std::vector<Event> events {{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if (expression)
        {
            events.push_back ({3000,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back ({3000,juce::MidiMessage::controllerEvent(1,74,118)});
            events.push_back ({3000,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render (processor, 22000, 128, events).left;
    };
    CHECK (difference (make (false), make (true)) > .001);
}

TEST_CASE ("Electric Garden is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ElectricGardenProcessor small, large;
    small.setCurrentProgram (30);
    large.setCurrentProgram (30);
    small.prepareToPlay (rate, 64);
    large.prepareToPlay (rate, 511);
    const auto a = render (small, 72000, 64, phrase());
    const auto b = render (large, 72000, 511, phrase());
    float maximum = 0.0f;
    for (size_t index = 0; index < a.left.size(); ++index)
        maximum = std::max (maximum, std::abs (a.left[index] - b.left[index]));
    CHECK (maximum < 1.0e-6f);
}

TEST_CASE ("Electric Garden recalls every control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::vector<std::pair<juce::String, float>> values {
        {"model",2},{"hardness",.83f},{"pickupPosition",.71f},{"pickupDistance",.19f},
        {"bark",.76f},{"bell",.62f},{"damper",.54f},{"decay",8.2f},{"release",1.7f},
        {"keyNoise",.48f},{"releaseNoise",.37f},{"sympathy",.66f},{"velocityCurve",-.42f},
        {"tone",9182},{"drive",.72f},{"amp",2},{"tremoloRate",7.4f},{"tremoloDepth",.68f},
        {"stereoPhase",127},{"chorus",.58f},{"room",.47f},{"width",.88f},{"output",-7.3f}
    };
    ElectricGardenProcessor source;
    for (const auto& value : values) setParameter (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    ElectricGardenProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Dense Electric Garden performances remain stable at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        ElectricGardenProcessor processor;
        processor.setCurrentProgram (30);
        processor.prepareToPlay (sampleRate, 257);
        std::vector<Event> events;
        for (int note = 28; note < 100; ++note)
        {
            events.push_back ({(note - 28) * 9, juce::MidiMessage::noteOn (1, note, 1.0f)});
            events.push_back ({(int) (sampleRate * .55) + (note - 28) * 5,
                               juce::MidiMessage::noteOff (1, note)});
        }
        const auto result = render (processor, (int) sampleRate, 257, events);
        INFO (sampleRate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("ElectricGarden hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ElectricGardenProcessor processor;
    checkHardMidiPanic (processor);
}
