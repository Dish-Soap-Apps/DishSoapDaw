#include <catch2/catch_test_macros.hpp>

#include "instruments/sampler/Sampler.h"

#include <cmath>

using namespace dishsoap;

TEST_CASE ("Sampler factory bank appends granular and matrix roles without changing legacy programs")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    SamplerProcessor processor;
    REQUIRE (processor.getNumPrograms() == 28);
    CHECK (processor.getProgramName (0) == "Init");
    CHECK (processor.getProgramName (19) == "Cinematic Reverse");
    CHECK (processor.getProgramName (20) == "Granular Freeze");
    CHECK (processor.getProgramName (21) == "Dust Cloud");
    CHECK (processor.getProgramName (22) == "Frozen Choir");
    CHECK (processor.getProgramName (23) == "Grain Scanner");
    CHECK (processor.getProgramName (24) == "Dual LFO Drift");
    CHECK (processor.getProgramName (25) == "Wheel Morph Cloud");
    CHECK (processor.getProgramName (26) == "Velocity Animator");
    CHECK (processor.getProgramName (27) == "Random Grain Orbit");

    for (int program = 0; program < processor.getNumPrograms(); ++program)
    {
        INFO (processor.getProgramName (program));
        processor.setCurrentProgram (program);
        bool parametersValid = true;
        for (auto* parameter : processor.getParameters())
        {
            parametersValid = parametersValid && parameter != nullptr
                           && std::isfinite (parameter->getValue())
                           && parameter->getValue() >= 0.0f
                           && parameter->getValue() <= 1.0f;
        }
        CHECK (parametersValid);
        const bool granular = processor.apvts.getRawParameterValue ("granular")->load() > 0.5f;
        const bool granularExpected = (program >= 20 && program <= 23) || program >= 25;
        CHECK (granular == granularExpected);
    }
}

TEST_CASE ("Sampler granular parameters survive its embedded-state round trip")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    SamplerProcessor original;
    original.setCurrentProgram (21);
    juce::MemoryBlock state;
    original.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    SamplerProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (restored.getCurrentProgram() == 21);
    for (const char* id : { "granular", "grainfreeze", "grainsize", "graindensity",
                            "grainpos", "grainspray", "grainpitch", "grainspread" })
    {
        INFO (id);
        REQUIRE (original.apvts.getRawParameterValue (id) != nullptr);
        REQUIRE (restored.apvts.getRawParameterValue (id) != nullptr);
        CHECK (std::abs (restored.apvts.getRawParameterValue (id)->load()
                       - original.apvts.getRawParameterValue (id)->load()) < 1.0e-6f);
    }
}

TEST_CASE ("Sampler modulation matrix parameters and expressive programs round trip")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    SamplerProcessor original;
    original.setCurrentProgram (25);
    CHECK ((int) original.apvts.getRawParameterValue ("mod1src")->load()
           == (int) dsp::ModSource::modWheel);
    CHECK ((int) original.apvts.getRawParameterValue ("mod1dst")->load()
           == (int) dsp::ModDestination::position);
    CHECK ((int) original.apvts.getRawParameterValue ("mod2src")->load()
           == (int) dsp::ModSource::pressure);

    juce::MemoryBlock state;
    original.getStateInformation (state);
    REQUIRE (state.getSize() > 0);
    SamplerProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());

    for (const char* id : { "lfo1shape", "lfo2shape", "lfo2rate",
                            "mod1src", "mod1dst", "mod1amt",
                            "mod2src", "mod2dst", "mod2amt",
                            "mod3src", "mod3dst", "mod3amt",
                            "mod4src", "mod4dst", "mod4amt" })
    {
        INFO (id);
        REQUIRE (original.apvts.getRawParameterValue (id) != nullptr);
        REQUIRE (restored.apvts.getRawParameterValue (id) != nullptr);
        CHECK (std::abs (restored.apvts.getRawParameterValue (id)->load()
                       - original.apvts.getRawParameterValue (id)->load()) < 1.0e-6f);
    }

    restored.setCurrentProgram (0);
    for (int slot = 1; slot <= 4; ++slot)
        CHECK ((int) restored.apvts.getRawParameterValue (
            "mod" + juce::String (slot) + "src")->load() == 0);
}

TEST_CASE ("Sampler routes pre-note MIDI expression through its local matrix")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    auto prepare = [] (SamplerProcessor& processor)
    {
        juce::AudioBuffer<float> source (1, 4096);
        for (int sample = 0; sample < source.getNumSamples(); ++sample)
            source.setSample (0, sample, 0.5f);
        juce::XmlElement root ("DishSoapSampler");
        root.setAttribute ("version", 3);
        auto* zones = root.createNewChildElement ("Zones");
        auto* zone = zones->createNewChildElement ("Zone");
        zone->setAttribute ("name", "Constant");
        zone->setAttribute ("rate", 48000.0);
        zone->setAttribute ("keyLow", 0);
        zone->setAttribute ("keyHigh", 127);
        zone->setAttribute ("velLow", 1);
        zone->setAttribute ("velHigh", 127);
        zone->setAttribute ("root", 60);
        zone->addTextElement (encodeAudioBase64 (source, 48000.0));
        juce::MemoryBlock state;
        juce::AudioProcessor::copyXmlToBinary (root, state);
        processor.setStateInformation (state.getData(), (int) state.getSize());
        processor.prepareToPlay (48000.0, 512);
        processor.setCurrentProgram (0);
        auto set = [&processor] (const char* id, float plain)
        {
            auto* parameter = processor.apvts.getParameter (id);
            REQUIRE (parameter != nullptr);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (plain));
        };
        set ("velsens", 0.0f);
        set ("mod1src", (float) dsp::ModSource::modWheel);
        set ("mod1dst", (float) dsp::ModDestination::level);
        set ("mod1amt", -1.0f);
    };

    auto render = [&] (int wheel)
    {
        SamplerProcessor processor;
        prepare (processor);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (3, 1, wheel), 0);
        midi.addEvent (juce::MidiMessage::noteOn (3, 60, 1.0f), 0);
        juce::AudioBuffer<float> output (2, 512);
        output.clear();
        processor.processBlock (output, midi);
        return output.getMagnitude (0, 0, output.getNumSamples());
    };

    CHECK (render (0) > 0.1f);
    CHECK (render (127) < 1.0e-6f);
}
#include "PluginPanicChecks.h"
TEST_CASE ("Sampler includes a portable playable starter and honours hard panic", "[starter][panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    SamplerProcessor processor;
    REQUIRE (processor.getSample() != nullptr);
    REQUIRE (processor.getSampleName().contains ("Starter"));
    checkHardMidiPanic (processor);
}
