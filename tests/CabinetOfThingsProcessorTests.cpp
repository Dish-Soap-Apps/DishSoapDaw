#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/cabinetofthings/CabinetOfThings.h"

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

    void setParameter (CabinetOfThingsProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    Result render (CabinetOfThingsProcessor& processor, int total, int blockSize,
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
            {0,juce::MidiMessage::noteOn(1,48,.70f)}, {0,juce::MidiMessage::noteOn(1,55,.76f)},
            {0,juce::MidiMessage::noteOn(1,60,.84f)}, {12000,juce::MidiMessage::noteOff(1,48)},
            {12000,juce::MidiMessage::noteOff(1,55)}, {12000,juce::MidiMessage::noteOff(1,60)},
            {16000,juce::MidiMessage::noteOn(1,52,.92f)}, {16000,juce::MidiMessage::noteOn(1,59,.82f)},
            {16000,juce::MidiMessage::noteOn(1,64,.88f)}, {35000,juce::MidiMessage::noteOff(1,52)},
            {35000,juce::MidiMessage::noteOff(1,59)}, {35000,juce::MidiMessage::noteOff(1,64)}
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

    std::vector<float> renderObject (int model, float strike = .36f, float material = .5f, float mallet = .5f)
    {
        CabinetOfThingsProcessor processor;
        setParameter (processor, "model", (float) model);
        setParameter (processor, "strike", strike);
        setParameter (processor, "material", material);
        setParameter (processor, "mallet", mallet);
        setParameter (processor, "room", 0.0f);
        setParameter (processor, "sympathy", 0.0f);
        setParameter (processor, "motionDepth", 0.0f);
        setParameter (processor, "drive", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 20000, 128, {{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    }
}

TEST_CASE ("Cabinet of Things accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CabinetOfThingsProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Cabinet of Things factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CabinetOfThingsProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init Kalimba");
    CHECK (names.getProgramName (31) == "Everything Sings");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        CabinetOfThingsProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 257);
        const auto result = render (processor, 50000, 257, phrase());
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-7);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("All six physical object families have distinct modal responses")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    std::array<std::vector<float>, 6> objects;
    for (int object = 0; object < 6; ++object) objects[(size_t) object] = renderObject (object);
    for (int first = 0; first < 6; ++first)
        for (int second = first + 1; second < 6; ++second)
            CHECK (difference (objects[(size_t) first], objects[(size_t) second]) > .001);
}

TEST_CASE ("Mallet strike position and material reshape the source")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CHECK (difference (renderObject (1,.16f,.4f,.4f), renderObject (1,.82f,.4f,.4f)) > .001);
    CHECK (difference (renderObject (3,.36f,.08f,.5f), renderObject (3,.36f,.94f,.5f)) > .001);
    CHECK (difference (renderObject (0,.36f,.5f,.05f), renderObject (0,.36f,.5f,.96f)) > .001);
}

TEST_CASE ("Sustain holds objects and panic damps them")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CabinetOfThingsProcessor processor;
    setParameter (processor, "release", .015f);
    processor.prepareToPlay (rate, 128);
    render (processor, 9000, 128, {
        {0,juce::MidiMessage::noteOn(1,57,.8f)},
        {1800,juce::MidiMessage::controllerEvent(1,64,127)},
        {3600,juce::MidiMessage::noteOff(1,57)} });
    CHECK (processor.uiActiveVoices.load() == 1);
    render (processor, 12000, 128, {{0,juce::MidiMessage::allSoundOff(1)}});
    CHECK (processor.uiActiveVoices.load() == 0);
}

TEST_CASE ("Pitch pressure timbre and mod wheel provide expressive control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (bool expression)
    {
        CabinetOfThingsProcessor processor;
        setParameter (processor, "motionDepth", .4f);
        processor.prepareToPlay (rate, 128);
        std::vector<Event> events {{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if (expression)
        {
            events.push_back ({2500,juce::MidiMessage::pitchWheel(1,12288)});
            events.push_back ({2500,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,74,118)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render (processor, 20000, 128, events).left;
    };
    CHECK (difference (make (false), make (true)) > .001);
}

TEST_CASE ("Cabinet of Things is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CabinetOfThingsProcessor small, large;
    small.setCurrentProgram (30);
    large.setCurrentProgram (30);
    small.prepareToPlay (rate, 64);
    large.prepareToPlay (rate, 511);
    const auto a = render (small, 64000, 64, phrase());
    const auto b = render (large, 64000, 511, phrase());
    float maximum = 0.0f;
    for (size_t index = 0; index < a.left.size(); ++index)
        maximum = std::max (maximum, std::abs (a.left[index] - b.left[index]));
    CHECK (maximum < 1.0e-6f);
}

TEST_CASE ("Cabinet of Things recalls every model and cabinet control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::vector<std::pair<juce::String, float>> values {
        {"model",5},{"mallet",.83f},{"strike",.71f},{"material",.76f},{"size",.62f},
        {"damping",.54f},{"body",.72f},{"buzz",.67f},{"mechanics",.58f},{"sympathy",.64f},
        {"attack",.27f},{"decay",8.2f},{"release",1.7f},{"velocityCurve",-.42f},
        {"tone",9182},{"drive",.72f},{"motionRate",3.4f},{"motionDepth",.68f},
        {"room",.47f},{"width",.88f},{"output",-7.3f},{"pitchRange",3}
    };
    CabinetOfThingsProcessor source;
    for (const auto& value : values) setParameter (source, value.first, value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation (stateBlock);
    CabinetOfThingsProcessor restored;
    restored.setStateInformation (stateBlock.getData(), (int) stateBlock.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Dense prepared objects remain stable at production sample rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        CabinetOfThingsProcessor processor;
        setParameter (processor, "model", 5.0f);
        setParameter (processor, "buzz", 1.0f);
        setParameter (processor, "drive", 1.0f);
        setParameter (processor, "body", 1.0f);
        setParameter (processor, "sympathy", 1.0f);
        setParameter (processor, "room", 1.0f);
        setParameter (processor, "output", 6.0f);
        processor.prepareToPlay (sampleRate, 257);
        std::vector<Event> events;
        for (int note = 24; note < 104; ++note)
        {
            events.push_back ({(note - 24) * 7, juce::MidiMessage::noteOn(1,note,1.0f)});
            events.push_back ({(int)(sampleRate*.48)+(note-24)*4, juce::MidiMessage::noteOff(1,note)});
        }
        const auto result = render (processor, (int) sampleRate, 257, events);
        INFO (sampleRate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
        CHECK (result.energy > 1.0e-7);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("CabinetOfThings hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CabinetOfThingsProcessor processor;
    checkHardMidiPanic (processor);
}
