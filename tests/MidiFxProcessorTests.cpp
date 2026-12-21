#include <catch2/catch_test_macros.hpp>

#include "midi-effects/chord/Chord.h"
#include "midi-effects/notefilter/NoteFilter.h"
#include "midi-effects/humanize/Humanize.h"
#include "dsp/MidiEventScheduler.h"
#include "dsp/MidiNoteRules.h"

#include <tuple>
#include <vector>

using namespace dishsoap;

namespace
{
    void setParameter (PluginBase& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct MidiEvent
    {
        int sample = 0;
        juce::MidiMessage message;
    };

    template <typename Processor>
    std::vector<MidiEvent> render (Processor& processor, int blockSize, int totalSamples,
                                   const std::vector<MidiEvent>& source)
    {
        processor.prepareToPlay (1000.0, blockSize);
        std::vector<MidiEvent> result;
        for (int block = 0; block < totalSamples; block += blockSize)
        {
            const int samples = juce::jmin (blockSize, totalSamples - block);
            juce::AudioBuffer<float> audio (2, samples);
            juce::MidiBuffer midi;
            for (const auto& event : source)
                if (event.sample >= block && event.sample < block + samples)
                    midi.addEvent (event.message, event.sample - block);
            processor.processBlock (audio, midi);
            for (const auto metadata : midi)
                result.push_back ({ block + metadata.samplePosition, metadata.getMessage() });
        }
        return result;
    }

    std::vector<std::tuple<int, int, bool, int>> signature (const std::vector<MidiEvent>& events)
    {
        std::vector<std::tuple<int, int, bool, int>> result;
        for (const auto& event : events)
            if (event.message.isNoteOnOrOff())
                result.emplace_back (event.sample, event.message.getNoteNumber(), event.message.isNoteOn(),
                                     juce::roundToInt (event.message.getFloatVelocity() * 127.0f));
        return result;
    }
}

TEST_CASE ("Fixed MIDI scheduler emits and cancels events across block boundaries")
{
    dsp::MidiEventScheduler<4> scheduler;
    REQUIRE (scheduler.schedule (juce::MidiMessage::noteOn (1, 60, 1.0f), 13, 7));
    juce::MidiBuffer first, second;
    scheduler.emitBlock (0, 8, first);
    CHECK (first.isEmpty());
    scheduler.emitBlock (8, 8, second);
    REQUIRE (second.getNumEvents() == 1);
    CHECK ((*second.begin()).samplePosition == 5);
    REQUIRE (scheduler.schedule (juce::MidiMessage::noteOff (1, 60), 20, 9));
    scheduler.cancelToken (9);
    juce::MidiBuffer cancelled;
    scheduler.emitBlock (16, 8, cancelled);
    CHECK (cancelled.isEmpty());
}

TEST_CASE ("Chord schedules strums and releases only the notes it owns")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ChordProcessor processor;
    setParameter (processor, "strum", 10.0f);
    const std::vector<MidiEvent> input {
        { 0, juce::MidiMessage::noteOn (1, 60, 0.8f) },
        { 35, juce::MidiMessage::noteOff (1, 60) }
    };
    const auto events = signature (render (processor, 8, 48, input));
    REQUIRE (events.size() == 6);
    CHECK (events[0] == std::tuple { 0, 60, true, 102 });
    CHECK (std::get<0> (events[1]) == 10);
    CHECK (std::get<1> (events[1]) == 64);
    CHECK (std::get<0> (events[2]) == 20);
    CHECK (std::get<1> (events[2]) == 67);
    for (size_t i = 3; i < events.size(); ++i)
    {
        CHECK (std::get<0> (events[i]) == 35);
        CHECK_FALSE (std::get<2> (events[i]));
    }
    CHECK (processor.getNumPrograms() == 10);
    CHECK (processor.getProgramName (0).startsWith ("Init"));
}

TEST_CASE ("Note Filter remembers transformed notes until their note-offs")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    NoteFilterProcessor processor;
    processor.prepareToPlay (48000.0, 64);
    setParameter (processor, "transpose", 12.0f);
    juce::AudioBuffer<float> audio (2, 64);
    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 60, 0.7f), 3);
    processor.processBlock (audio, on);
    REQUIRE (on.getNumEvents() == 1);
    CHECK ((*on.begin()).getMessage().getNoteNumber() == 72);

    setParameter (processor, "transpose", -12.0f);
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 60), 5);
    processor.processBlock (audio, off);
    REQUIRE (off.getNumEvents() == 1);
    CHECK ((*off.begin()).getMessage().getNoteNumber() == 72);

    setParameter (processor, "transpose", 0.0f);
    setParameter (processor, "scale", 1.0f);
    setParameter (processor, "policy", 0.0f);
    juce::MidiBuffer blocked;
    blocked.addEvent (juce::MidiMessage::noteOn (1, 61, 0.8f), 0);
    processor.processBlock (audio, blocked);
    CHECK (blocked.isEmpty());
    CHECK_FALSE (processor.uiPassed.load());
    CHECK (processor.getNumPrograms() == 10);
}

TEST_CASE ("Humanize is deterministic and independent of callback size")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    HumanizeProcessor small, large;
    for (auto* processor : { &small, &large })
    {
        setParameter (*processor, "curve", 4.0f);
        setParameter (*processor, "amount", 0.7f);
        setParameter (*processor, "velrand", 10.0f);
        setParameter (*processor, "timing", 20.0f);
        setParameter (*processor, "seed", 4321.0f);
    }
    const std::vector<MidiEvent> input {
        { 2, juce::MidiMessage::noteOn (1, 60, 0.30f) },
        { 7, juce::MidiMessage::noteOn (1, 64, 0.85f) },
        { 30, juce::MidiMessage::noteOff (1, 60) },
        { 34, juce::MidiMessage::noteOff (1, 64) }
    };
    const auto a = signature (render (small, 7, 70, input));
    const auto b = signature (render (large, 32, 70, input));
    CHECK (a == b);
    REQUIRE (a.size() == 4);
    CHECK (std::get<0> (a[0]) >= 2);
    CHECK (std::get<0> (a[0]) <= 22);
    CHECK (std::get<0> (a[2]) > std::get<0> (a[0]));
    CHECK (small.getNumPrograms() == 10);
}

TEST_CASE ("MIDI note rules cover scale direction and velocity curves")
{
    CHECK (dsp::scaleContains (60, 0, dsp::Scale::major));
    CHECK_FALSE (dsp::scaleContains (61, 0, dsp::Scale::major));
    CHECK (dsp::conformToScale (61, 0, dsp::Scale::major, dsp::ScalePolicy::nearest) == 60);
    CHECK (dsp::conformToScale (61, 0, dsp::Scale::major, dsp::ScalePolicy::up) == 62);
    CHECK (dsp::conformToScale (61, 0, dsp::Scale::major, dsp::ScalePolicy::block) == -1);
    CHECK (dsp::shapeVelocity (0.25f, dsp::VelocityCurve::soft, 1.0f) > 0.25f);
    CHECK (dsp::shapeVelocity (0.25f, dsp::VelocityCurve::hard, 1.0f) < 0.25f);
}

TEST_CASE ("Note Filter reference-counts overlapping notes mapped to the same pitch")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    NoteFilterProcessor processor;
    processor.prepareToPlay (48000.0, 64);
    setParameter (processor, "root", 0.0f);   // C
    setParameter (processor, "scale", 1.0f);  // Major
    setParameter (processor, "policy", 1.0f); // Nearest (61 -> 60)

    juce::AudioBuffer<float> audio (2, 64);
    juce::MidiBuffer block1;
    block1.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
    block1.addEvent (juce::MidiMessage::noteOn (1, 61, 0.8f), 4);
    processor.processBlock (audio, block1);

    // Releasing C#4 must not kill C4 while C4 is still held.
    juce::MidiBuffer block2;
    block2.addEvent (juce::MidiMessage::noteOff (1, 61), 2);
    processor.processBlock (audio, block2);
    CHECK (block2.isEmpty());

    // Releasing C4 now drops refcount to 0 and emits noteOff(60).
    juce::MidiBuffer block3;
    block3.addEvent (juce::MidiMessage::noteOff (1, 60), 6);
    processor.processBlock (audio, block3);
    REQUIRE (block3.getNumEvents() == 1);
    CHECK ((*block3.begin()).getMessage().isNoteOff());
    CHECK ((*block3.begin()).getMessage().getNoteNumber() == 60);
}
