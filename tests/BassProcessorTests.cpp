#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/bass/Bass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;
    void setValue (BassProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id); REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Event { int sample; juce::MidiMessage message; };
    struct Render { std::vector<float> left, right; bool finite = true; float peak = 0; double energy = 0; };

    Render render (BassProcessor& processor, int totalSamples, int blockSize,
                   const std::vector<Event>& events)
    {
        Render result; result.left.resize ((size_t) totalSamples); result.right.resize ((size_t) totalSamples);
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position); juce::MidiBuffer midi;
            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + count)
                    midi.addEvent (event.message, event.sample - position);
            juce::AudioBuffer<float> audio (2, count); audio.clear(); processor.processBlock (audio, midi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
                {
                    const float value = audio.getSample (channel, sample);
                    result.finite = result.finite && std::isfinite (value);
                    result.peak = std::max (result.peak, std::abs (value));
                    result.energy += static_cast<double> (value) * value;
                    (channel == 0 ? result.left : result.right)[(size_t) (position + sample)] = value;
                }
        }
        return result;
    }

    std::vector<Event> phrase()
    {
        return { { 0, juce::MidiMessage::noteOn (1, 36, .82f) },
                 { 18000, juce::MidiMessage::noteOn (1, 43, .74f) },
                 { 33000, juce::MidiMessage::noteOff (1, 43) },
                 { 42000, juce::MidiMessage::noteOn (1, 39, .92f) },
                 { 66000, juce::MidiMessage::noteOff (1, 39) },
                 { 70000, juce::MidiMessage::noteOff (1, 36) } };
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b)
    {
        double sum = 0; for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
        { const double delta = static_cast<double> (a[i]) - b[i]; sum += delta * delta; }
        return sum;
    }
}

TEST_CASE ("Bass accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono()); stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono)); CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Bass program is audible finite and speaker safe")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor names;
    REQUIRE (names.getNumPrograms() == 32); CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (31) == "Abyss Alarm");
    const std::vector<Event> notes { { 0, juce::MidiMessage::noteOn (1, 36, .82f) },
                                     { 48000, juce::MidiMessage::noteOff (1, 36) } };
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        BassProcessor processor; processor.setCurrentProgram (program); processor.prepareToPlay (sampleRate, 257);
        const auto result = render (processor, 72000, 257, notes);
        INFO (program << ": " << names.getProgramName (program)); CHECK (result.finite);
        CHECK (result.energy > 1.0e-6); CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("Bass note priority selects last low and high notes")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (int priority = 0; priority < 3; ++priority)
    {
        BassProcessor processor; setValue (processor, "priority", (float) priority);
        processor.prepareToPlay (sampleRate, 128);
        render (processor, 256, 128, { {0, juce::MidiMessage::noteOn (1, 48, .8f)},
                                       {1, juce::MidiMessage::noteOn (1, 36, .8f)},
                                       {2, juce::MidiMessage::noteOn (1, 43, .8f)} });
        INFO (priority); CHECK (processor.uiNote.load() == (priority == 0 ? 43 : priority == 1 ? 36 : 48));
    }
}

TEST_CASE ("Legato glide approaches a new note without jumping")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor processor;
    setValue (processor, "legato", 1); setValue (processor, "glide", 400);
    processor.prepareToPlay (sampleRate, 128);
    render (processor, 2400, 128, { {0, juce::MidiMessage::noteOn (1, 36, .8f)},
                                    {1200, juce::MidiMessage::noteOn (1, 48, .8f)} });
    CHECK (processor.uiFundamental.load() > 65.4f); CHECK (processor.uiFundamental.load() < 130.8f);
    render (processor, 96000, 128, {}); CHECK (processor.uiFundamental.load() == Approx (130.81f).margin (.6f));
}

TEST_CASE ("Legato retriggers a note that starts during the last note's release")
{
    // Two separate notes with a short gap: the second lands inside the first
    // one's release. It must play its own attack and hold, not fade out with
    // the first, whatever the gap.
    for (const int gapMs : { 0, 20, 50, 100 })
    {
        INFO ("gap " << gapMs << " ms");
        juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor processor;
        setValue (processor, "legato", 1);
        processor.prepareToPlay (sampleRate, 128);
        const int firstOff = 12000, secondOn = firstOff + (int) (sampleRate * gapMs / 1000.0) + 1;
        const auto result = render (processor, secondOn + 24000, 128,
            { { 0, juce::MidiMessage::noteOn (1, 36, .8f) }, { firstOff, juce::MidiMessage::noteOff (1, 36) },
              { secondOn, juce::MidiMessage::noteOn (1, 43, .8f) } });
        REQUIRE (result.finite);
        // 0.25 s into the second, still-held note: well above silence.
        double energy = 0.0;
        const int from = secondOn + 12000;
        for (int i = from; i < from + 2400; ++i)
            energy += (double) result.left[(size_t) i] * result.left[(size_t) i];
        CHECK (std::sqrt (energy / 2400.0) > 0.01);
    }
}

TEST_CASE ("Phase-stable Bass attacks and noise layers are deterministic")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor first, second;
    first.setCurrentProgram (6); second.setCurrentProgram (6);
    first.prepareToPlay (sampleRate, 128); second.prepareToPlay (sampleRate, 128);
    const auto firstRender = render (first, 48000, 128, phrase());
    const auto secondRender = render (second, 48000, 128, phrase());
    float maximumDifference = 0;
    for (size_t sample = 0; sample < firstRender.left.size(); ++sample)
        maximumDifference = std::max (maximumDifference,
            std::abs (firstRender.left[sample] - secondRender.left[sample]));
    CHECK (maximumDifference == Approx (0).margin (0));
}

TEST_CASE ("Sustain holds and all-notes-off releases the Bass")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor processor; processor.prepareToPlay (sampleRate, 128);
    render (processor, 24000, 128, { {0, juce::MidiMessage::noteOn (1, 36, .8f)},
        {4000, juce::MidiMessage::controllerEvent (1, 64, 127)},
        {8000, juce::MidiMessage::noteOff (1, 36)} });
    CHECK (processor.uiNote.load() == 36);
    render (processor, 48000, 128, { {0, juce::MidiMessage::allSoundOff (1)} });
    CHECK (processor.uiEnergy.load() < .01f);
}

TEST_CASE ("Pick and growl stages produce genuinely different spectra")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto make = [] (float pluck, float growl)
    {
        BassProcessor processor; setValue (processor, "pluck", pluck); setValue (processor, "growl", growl);
        setValue (processor, "output", -14); processor.prepareToPlay (sampleRate, 128);
        return render (processor, 48000, 128, { {0, juce::MidiMessage::noteOn (1, 40, .9f)} }).left;
    };
    const auto clean = make (0, 0), picked = make (1, 0), growled = make (0, 1);
    CHECK (difference (clean, picked) > .001); CHECK (difference (clean, growled) > .001);
}

TEST_CASE ("Bass rendering is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    BassProcessor smallProcessor, largeProcessor; smallProcessor.setCurrentProgram (22); largeProcessor.setCurrentProgram (22);
    smallProcessor.prepareToPlay (sampleRate, 64); largeProcessor.prepareToPlay (sampleRate, 511);
    const auto small = render (smallProcessor, 96000, 64, phrase());
    const auto large = render (largeProcessor, 96000, 511, phrase());
    float maximumDifference = 0;
    for (size_t sample = 0; sample < small.left.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small.left[sample] - large.left[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Bass recalls all twenty-seven controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; BassProcessor source;
    const std::array<std::pair<juce::String, float>, 27> values {{
        {"wave",3},{"subOctave",1},{"sub",.713f},{"detune",17.2f},{"phaseLock",0},{"legato",0},
        {"priority",2},{"glide",347},{"attack",.123f},{"decay",.876f},{"sustain",.432f},{"release",1.234f},
        {"cutoff",2345},{"resonance",.731f},{"filterAmount",-.42f},{"filterDecay",1.134f},
        {"drive",.623f},{"growl",.842f},{"growlTone",1423},{"pluck",.534f},{"pickTone",7654},
        {"punch",.671f},{"body",.392f},{"velocity",.583f},{"width",.734f},{"chorus",.491f},{"output",-7.3f}
    }};
    for (const auto& value : values) setValue (source, value.first, value.second);
    juce::MemoryBlock state; source.getStateInformation (state); BassProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load() == Approx (value.second).margin (.011f));
}

TEST_CASE ("Bass remains bounded under dense repeated MIDI")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        BassProcessor processor; processor.setCurrentProgram (31); processor.prepareToPlay (rate, 257);
        std::vector<Event> events; const int total = (int) rate;
        for (int sample = 0, note = 24; sample < total; sample += 97, note = 24 + (note + 7) % 48)
        {
            events.push_back ({ sample, juce::MidiMessage::noteOn (1, note, 1.0f) });
            if (sample + 53 < total) events.push_back ({ sample + 53, juce::MidiMessage::noteOff (1, note) });
        }
        const auto result = render (processor, total, 257, events);
        INFO (rate); CHECK (result.finite); CHECK (result.peak <= 1.0001f);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("Bass hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BassProcessor processor;
    checkHardMidiPanic (processor);
}

TEST_CASE ("Bass losing priority note does not retrigger or overwrite active note velocity")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto run = [] (bool addLosingNote)
    {
        BassProcessor processor;
        setValue (processor, "priority", 1.0f); // Low
        setValue (processor, "legato", 0.0f);
        setValue (processor, "glide", 0.0f);
        processor.prepareToPlay (sampleRate, 128);
        std::vector<Event> events { { 0, juce::MidiMessage::noteOn (1, 36, 0.9f) } };
        if (addLosingNote)
            events.push_back ({ 4096, juce::MidiMessage::noteOn (1, 48, 0.1f) });
        return render (processor, 12000, 128, events).left;
    };
    const auto baseline = run (false);
    const auto withLosing = run (true);
    CHECK (difference (baseline, withLosing) == Approx (0.0).margin (1.0e-12));
}
