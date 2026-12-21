#include <catch2/catch_test_macros.hpp>

#include "instruments/guitar/Guitar.h"
#include "dsp/GuitarChords.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace dishsoap;

namespace
{
    struct GuitarJuceFixture { juce::ScopedJuceInitialiser_GUI initialiseJuce; };

    struct TimedMidi
    {
        int sample = 0;
        juce::MidiMessage message;
    };

    struct ProgramRenderStats
    {
        bool finite = true;
        float peak = 0.0f;
    };

    ProgramRenderStats renderFactoryProgram (int program)
    {
        constexpr int sampleRate = 48000;
        constexpr int blockSize = 128;
        constexpr int totalSamples = sampleRate / 4;
        GuitarProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, blockSize);

        ProgramRenderStats stats;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            if (position == 0)
                for (const int note : { 40, 47, 52, 55, 59, 64 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 104), 0);
            processor.processBlock (block, midi);

            for (int channel = 0; channel < block.getNumChannels(); ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = block.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                }
        }
        return stats;
    }

    void processMidiBlock (GuitarProcessor& processor,
                           std::initializer_list<juce::MidiMessage> messages)
    {
        juce::AudioBuffer<float> block (2, 128);
        juce::MidiBuffer midi;
        for (const auto& message : messages)
            midi.addEvent (message, 0);
        processor.processBlock (block, midi);
    }

    void setRealValue (GuitarProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void prepareLifecycleTest (GuitarProcessor& processor)
    {
        setRealValue (processor, "body", 0.0f);
        setRealValue (processor, "coupling", 0.0f);
        setRealValue (processor, "humanize", 0.0f);
        setRealValue (processor, "legato", 0.0f);
        setRealValue (processor, "release", 0.025f);
        setRealValue (processor, "decay", 8.0f);
        processor.prepareToPlay (48000.0, 128);
    }

    std::vector<float> renderMidi (GuitarProcessor& processor,
                                  const std::vector<TimedMidi>& events,
                                  int totalSamples = 24000, int blockSize = 128)
    {
        std::vector<float> output ((size_t) totalSamples * 2u);
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + count)
                    midi.addEvent (event.message, event.sample - position);
            processor.processBlock (block, midi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
                    output[(size_t) (position + sample) * 2u + (size_t) channel]
                        = block.getSample (channel, sample);
        }
        return output;
    }

    double tailRms (const std::vector<float>& output, int startSample)
    {
        double sum = 0.0;
        for (size_t i = (size_t) startSample * 2u; i < output.size(); ++i)
            sum += (double) output[i] * output[i];
        return std::sqrt (sum / (double) (output.size() - (size_t) startSample * 2u));
    }

    double estimatePitch (const std::vector<float>& output, double expected)
    {
        const int minimumLag = (int) (48000.0 / (expected * 1.2));
        const int maximumLag = (int) (48000.0 / (expected * 0.8));
        double bestScore = -1.0;
        int bestLag = minimumLag;
        for (int lag = minimumLag; lag <= maximumLag; ++lag)
        {
            double correlation = 0.0, energyA = 0.0, energyB = 0.0;
            for (int i = 2400; i < 7200; ++i)
            {
                const double a = output[(size_t) i * 2u];
                const double b = output[(size_t) (i + lag) * 2u];
                correlation += a * b;
                energyA += a * a;
                energyB += b * b;
            }
            const double score = correlation / std::sqrt (std::max (1.0e-30, energyA * energyB));
            if (score > bestScore)
            {
                bestScore = score;
                bestLag = lag;
            }
        }
        return 48000.0 / (double) bestLag;
    }

    std::vector<float> renderPerformance (int blockSize)
    {
        constexpr int sampleRate = 48000;
        constexpr int totalSamples = sampleRate;
        GuitarProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);

        auto setRealValue = [&] (const char* id, float value)
        {
            auto* parameter = processor.apvts.getParameter (id);
            REQUIRE (parameter != nullptr);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };
        setRealValue ("mode", 1.0f);
        setRealValue ("strum", 70.0f);
        setRealValue ("humanize", 0.2f);
        setRealValue ("double", 0.55f);

        std::vector<TimedMidi> events;
        for (const int note : { 40, 43, 47, 50, 52, 55, 59, 64 })
            events.push_back ({ 0, juce::MidiMessage::noteOn (1, note, (juce::uint8) 104) });
        events.push_back ({ 12000, juce::MidiMessage::pitchWheel (1, 10100) });
        events.push_back ({ 16000, juce::MidiMessage::controllerEvent (1, 1, 92) });
        events.push_back ({ 20000, juce::MidiMessage::controllerEvent (1, 64, 127) });
        for (const int note : { 40, 43, 47, 50, 52, 55, 59, 64 })
            events.push_back ({ 24000, juce::MidiMessage::noteOff (1, note) });
        events.push_back ({ 30000, juce::MidiMessage::controllerEvent (1, 64, 0) });

        std::stable_sort (events.begin(), events.end(), [] (const TimedMidi& a, const TimedMidi& b)
        {
            return a.sample < b.sample;
        });

        std::vector<float> output ((size_t) totalSamples * 2u, 0.0f);
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + count)
                    midi.addEvent (event.message, event.sample - position);
            processor.processBlock (block, midi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
                    output[(size_t) (position + sample) * 2u + (size_t) channel]
                        = block.getSample (channel, sample);
        }
        return output;
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar processor exposes a validated production-oriented factory bank")
{
    GuitarProcessor processor;
    CHECK (processor.getNumPrograms() == 44);
    CHECK (processor.getProgramName (0) == "Init");
    CHECK (processor.getProgramName (8) == "Rhythm: Thrash Double");
    CHECK (processor.getProgramName (9) == "Drop D: Modern Tight");
    CHECK (processor.getProgramName (12) == "Picked: Soft Pick");
    CHECK (processor.getProgramName (16) == "Palm Mute: Single Notes");
    CHECK (processor.getProgramName (19) == "Chug: Metal Gallop");
    CHECK (processor.getProgramName (38) == "Studio: Strat Glass");
    CHECK (processor.getProgramName (42) == "Metal: Modern Djent DI");
    CHECK (processor.getProgramName (43) == "Acoustic: Shimmer Strum");
    CHECK (processor.apvts.getParameter ("pickhard") != nullptr);
    CHECK (processor.apvts.getParameter ("palmtight") != nullptr);
    CHECK (processor.apvts.getParameter ("palmpos") != nullptr);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar chord programs switch chord mode on and other programs leave it off")
{
    // Both loaded with Chord Off: the bank's defaults had no "chord" entry, and
    // a program could only override a setting that was already in that list.
    GuitarProcessor processor;
    const auto chordAfterLoading = [&processor] (const juce::String& wanted)
    {
        for (int program = 0; program < processor.getNumPrograms(); ++program)
            if (processor.getProgramName (program) == wanted)
            {
                processor.setCurrentProgram (program);
                return juce::roundToInt (processor.apvts.getRawParameterValue ("chord")->load());
            }
        return -1;
    };
    CHECK (chordAfterLoading ("Chord: One-Finger Power") == dsp::guitarChordPower5);
    CHECK (chordAfterLoading ("Chord: Clean Open Major") == dsp::guitarChordMajor);
    CHECK (chordAfterLoading ("Chug: Power Chords") == dsp::guitarChordOff);
    CHECK (chordAfterLoading ("Init") == dsp::guitarChordOff);

    // One held root really sounds as a chord.
    for (const auto* name : { "Chord: One-Finger Power", "Chord: Clean Open Major" })
    {
        INFO (name);
        GuitarProcessor player;
        for (int program = 0; program < player.getNumPrograms(); ++program)
            if (player.getProgramName (program) == name)
                player.setCurrentProgram (program);
        player.prepareToPlay (48000, 128);
        juce::AudioBuffer<float> block (2, 128);
        block.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 43, 0.8f), 0);
        player.processBlock (block, midi);
        CHECK (player.uiVoicedNoteCount.load() >= 2);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar performance is deterministic and callback-size invariant")
{
    const auto small = renderPerformance (64);
    const auto large = renderPerformance (511);
    REQUIRE (small.size() == large.size());

    float peak = 0.0f, maximumDifference = 0.0f;
    bool allFinite = true;
    for (size_t i = 0; i < small.size(); ++i)
    {
        allFinite = allFinite && std::isfinite (small[i]) && std::isfinite (large[i]);
        peak = std::max (peak, std::abs (small[i]));
        maximumDifference = std::max (maximumDifference, std::abs (small[i] - large[i]));
    }
    CHECK (allFinite);
    CHECK (peak > 0.01f);
    CHECK (peak < 4.0f);
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Every Guitar factory program renders finite bounded audio")
{
    GuitarProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        INFO ("program " << program << ": " << names.getProgramName (program));
        const auto stats = renderFactoryProgram (program);
        CHECK (stats.finite);
        CHECK (stats.peak > 0.001f);
        CHECK (stats.peak < 4.0f);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar overlapping notes perform hammer-ons, pull-offs and slides")
{
    GuitarProcessor processor;
    processor.prepareToPlay (48000.0, 128);

    processMidiBlock (processor, { juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100) });
    CHECK (processor.uiLegatoGesture.load() == -1);
    processMidiBlock (processor, { juce::MidiMessage::noteOn (1, 54, (juce::uint8) 96) });
    CHECK (processor.uiLegatoGesture.load() == (int) dsp::GuitarLegatoGesture::hammerOn);
    processMidiBlock (processor, { juce::MidiMessage::noteOff (1, 54) });
    CHECK (processor.uiLegatoGesture.load() == (int) dsp::GuitarLegatoGesture::pullOff);

    GuitarProcessor sliding;
    sliding.prepareToPlay (48000.0, 128);
    processMidiBlock (sliding, { juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100) });
    processMidiBlock (sliding, { juce::MidiMessage::noteOn (1, 59, (juce::uint8) 96) });
    CHECK (sliding.uiLegatoGesture.load() == (int) dsp::GuitarLegatoGesture::slide);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar keyswitches and standard MIDI controllers override performance safely")
{
    GuitarProcessor keyed;
    keyed.prepareToPlay (48000.0, 128);
    processMidiBlock (keyed, { juce::MidiMessage::noteOn (1, 25, (juce::uint8) 100),
                               juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100) });
    CHECK (keyed.uiEffectiveArticulation.load() == (int) dsp::GuitarArticulation::palmMute);

    GuitarProcessor controlled;
    setRealValue (controlled, "legato", 0.0f);
    controlled.prepareToPlay (48000.0, 128);
    processMidiBlock (controlled, { juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100) });
    processMidiBlock (controlled, { juce::MidiMessage::controllerEvent (1, 68, 127),
                                    juce::MidiMessage::noteOn (1, 54, (juce::uint8) 96) });
    CHECK (controlled.uiLegatoGesture.load() == (int) dsp::GuitarLegatoGesture::hammerOn);

    GuitarProcessor forcedSlide;
    forcedSlide.prepareToPlay (48000.0, 128);
    processMidiBlock (forcedSlide, { juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100) });
    processMidiBlock (forcedSlide, { juce::MidiMessage::controllerEvent (1, 65, 127),
                                     juce::MidiMessage::controllerEvent (1, 5, 32),
                                     juce::MidiMessage::noteOn (1, 54, (juce::uint8) 96) });
    CHECK (forcedSlide.uiLegatoGesture.load() == (int) dsp::GuitarLegatoGesture::slide);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar reports deterministic reduction of oversized MIDI chords")
{
    GuitarProcessor processor;
    processor.prepareToPlay (48000.0, 128);
    processMidiBlock (processor, {
        juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 43, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 55, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 59, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 47, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100),
        juce::MidiMessage::noteOn (1, 50, (juce::uint8) 100) });
    CHECK (processor.uiInputNoteCount.load() == 8);
    CHECK (processor.uiVoicedNoteCount.load() == 6);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar note-off cancels pending strums and double tracking", "[guitar-lifecycle]")
{
    for (int blockSize : { 1, 64, 511 })
    {
        INFO (blockSize);
        GuitarProcessor strummed;
        prepareLifecycleTest (strummed);
        setRealValue (strummed, "mode", 1.0f);
        setRealValue (strummed, "strum", 120.0f);
        std::vector<TimedMidi> events;
        for (int note : { 40, 45, 50, 55, 59, 64 })
            events.push_back ({ 0, juce::MidiMessage::noteOn (1, note, (juce::uint8) 110) });
        for (int note : { 40, 45, 50, 55, 59, 64 })
            events.push_back ({ 960, juce::MidiMessage::noteOff (1, note) });
        CHECK (tailRms (renderMidi (strummed, events, 24000, blockSize), 12000) < 1.0e-5);

        GuitarProcessor doubled;
        prepareLifecycleTest (doubled);
        setRealValue (doubled, "double", 1.0f);
        CHECK (tailRms (renderMidi (doubled, {
            { 0, juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) },
            { 1, juce::MidiMessage::noteOff (1, 52) } }, 24000, blockSize), 4800) < 1.0e-5);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar panic works within a block and leaves later notes playable", "[guitar-lifecycle]")
{
    for (int cc : { 120, 123 })
    {
        INFO (cc);
        GuitarProcessor processor;
        prepareLifecycleTest (processor);
        setRealValue (processor, "double", 1.0f);
        if (cc == 120)
        {
            setRealValue (processor, "body", 1.0f);
            setRealValue (processor, "coupling", 1.0f);
        }
        const auto audio = renderMidi (processor, {
            { 0, juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) },
            { 127, juce::MidiMessage::controllerEvent (1, cc, 0) } });
        CHECK (tailRms (audio, 4800) < 1.0e-5);
        if (cc == 120)
            CHECK (tailRms (audio, 127) <= 0.0);
        CHECK (tailRms (renderMidi (processor, {
            { 0, juce::MidiMessage::noteOn (1, 55, (juce::uint8) 110) } }), 4800) > 0.001);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar sustain holds pending voices and controller reset releases them", "[guitar-lifecycle]")
{
    for (int releaseController : { 64, 121 })
    {
        INFO (releaseController);
        GuitarProcessor processor;
        prepareLifecycleTest (processor);
        setRealValue (processor, "double", 1.0f);
        const auto held = renderMidi (processor, {
            { 0, juce::MidiMessage::controllerEvent (1, 64, 127) },
            { 1, juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) },
            { 2, juce::MidiMessage::controllerEvent (1, 123, 0) } }, 9600);
        CHECK (tailRms (held, 4800) > 0.001);
        const auto released = renderMidi (processor, {
            { 0, juce::MidiMessage::controllerEvent (1, releaseController, 0) } });
        CHECK (tailRms (released, 4800) < 1.0e-5);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar fresh and delayed notes respect a pre-held pitch bend", "[guitar-lifecycle]")
{
    for (int articulation : { 0, 3 })
    {
        INFO (articulation);
        GuitarProcessor processor;
        prepareLifecycleTest (processor);
        setRealValue (processor, "articulation", (float) articulation);
        setRealValue (processor, "double", 1.0f);
        const auto audio = renderMidi (processor, {
            { 0, juce::MidiMessage::pitchWheel (1, 16383) },
            { 1, juce::MidiMessage::noteOn (1, 45, (juce::uint8) 110) } });
        const double expected = 110.0 * std::pow (2.0, 2.0 / 12.0)
                              * (articulation == 3 ? 2.0 : 1.0);
        CHECK (std::abs (estimatePitch (audio, expected) - expected) < 2.0);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar repeated palm-muted pitches pick again and balance overlapping releases", "[guitar-lifecycle]")
{
    GuitarProcessor processor;
    prepareLifecycleTest (processor);
    setRealValue (processor, "legato", 1.0f);
    setRealValue (processor, "articulation", 1.0f);
    const auto on = juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110);
    processMidiBlock (processor, { on });
    processMidiBlock (processor, { on });
    CHECK (processor.uiLegatoGesture.load() == -1);

    // The first note-off belongs to the older overlapping key press, not the newest pick.
    setRealValue (processor, "articulation", 0.0f);
    processMidiBlock (processor, { juce::MidiMessage::controllerEvent (1, 120, 0) });
    processMidiBlock (processor, { on });
    processMidiBlock (processor, { on });
    const auto held = renderMidi (processor, {
        { 0, juce::MidiMessage::noteOff (1, 52) } }, 9600);
    CHECK (tailRms (held, 4800) > 0.001);
    const auto released = renderMidi (processor, {
        { 0, juce::MidiMessage::noteOff (1, 52) } });
    CHECK (tailRms (released, 4800) < 1.0e-5);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar prepare resets stroke and sympathetic-string history", "[guitar-lifecycle]")
{
    GuitarProcessor processor;
    processor.prepareToPlay (48000.0, 128);
    const std::vector<TimedMidi> events {
        { 0, juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) } };
    const auto first = renderMidi (processor, events);
    processor.prepareToPlay (48000.0, 128);
    CHECK (renderMidi (processor, events) == first);

    setRealValue (processor, "articulation", 1.0f);
    renderMidi (processor, { { 0, juce::MidiMessage::noteOn (1, 40, (juce::uint8) 120) },
                            { 1000, juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100) } });
    setRealValue (processor, "articulation", 0.0f);
    processor.prepareToPlay (48000.0, 128);
    CHECK (renderMidi (processor, events) == first);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar same-sample MIDI ordering and dense-stream panic are preserved", "[guitar-lifecycle]")
{
    GuitarProcessor processor;
    prepareLifecycleTest (processor);
    const auto on = juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110);
    const auto off = juce::MidiMessage::noteOff (1, 52);
    CHECK (tailRms (renderMidi (processor, { { 0, on }, { 0, off } }), 4800) < 1.0e-5);
    CHECK (tailRms (renderMidi (processor, { { 0, off }, { 0, on } }), 4800) > 0.001);

    setRealValue (processor, "double", 1.0f);
    setRealValue (processor, "mode", 1.0f);
    setRealValue (processor, "strum", 120.0f);
    std::vector<TimedMidi> dense;
    for (int i = 0; i < 300; ++i)
        dense.push_back ({ i, juce::MidiMessage::noteOn (1, 40 + i % 48, (juce::uint8) 110) });
    dense.push_back ({ 301, juce::MidiMessage::controllerEvent (1, 120, 0) });
    CHECK (tailRms (renderMidi (processor, dense, 24000, 512), 301) <= 0.0);
    CHECK (tailRms (renderMidi (processor, { { 0, on } }), 4800) > 0.001);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar cancelled picks do not cancel later repetitions", "[guitar-lifecycle]")
{
    GuitarProcessor processor;
    prepareLifecycleTest (processor);
    setRealValue (processor, "double", 1.0f);
    const auto on = juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110);
    const auto off = juce::MidiMessage::noteOff (1, 52);
    const auto audio = renderMidi (processor, {
        { 0, on }, { 1, off }, { 800, on }, { 5000, off } });
    const std::vector<float> middle (audio.begin() + 1400 * 2, audio.begin() + 3600 * 2);
    CHECK (tailRms (middle, 0) > 0.001);
    CHECK (tailRms (audio, 10000) < 1.0e-5);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar mixed lifecycle events are independent of callback boundaries", "[guitar-lifecycle]")
{
    const auto on = juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110);
    const auto off = juce::MidiMessage::noteOff (1, 52);
    const std::array<juce::uint8, 128> unsupportedSysEx {};
    const std::vector<TimedMidi> events {
        { 0, juce::MidiMessage::pitchWheel (1, 12288) },
        { 1, on }, { 64, off }, { 64, on },
        { 70, juce::MidiMessage::createSysExMessage (unsupportedSysEx.data(), (int) unsupportedSysEx.size()) },
        { 128, juce::MidiMessage::controllerEvent (1, 64, 127) },
        { 129, off },
        { 511, juce::MidiMessage::controllerEvent (1, 121, 0) },
        { 512, juce::MidiMessage::noteOn (1, 25, (juce::uint8) 100) },
        { 512, on }, { 800, on }, { 850, off },
        { 900, juce::MidiMessage::channelPressureChange (1, 100) },
        { 1024, off }, { 1024, on },
        { 1100, juce::MidiMessage::controllerEvent (1, 123, 0) },
        { 1200, juce::MidiMessage::controllerEvent (1, 64, 127) },
        { 1201, on }, { 1202, off },
        { 1250, juce::MidiMessage::controllerEvent (1, 120, 0) },
        { 1250, on },
        { 4096, juce::MidiMessage::controllerEvent (1, 64, 0) },
        { 4500, off } };
    std::vector<float> reference;
    for (int blockSize : { 1, 64, 127, 511 })
    {
        INFO (blockSize);
        GuitarProcessor processor;
        prepareLifecycleTest (processor);
        setRealValue (processor, "legato", 1.0f);
        setRealValue (processor, "double", 0.8f);
        setRealValue (processor, "humanize", 0.4f);
        const auto audio = renderMidi (processor, events, 9600, blockSize);
        if (reference.empty())
            reference = audio;
        float difference = 0.0f;
        for (size_t i = 0; i < audio.size(); ++i)
            difference = std::max (difference, std::abs (audio[i] - reference[i]));
        CHECK (difference < 1.0e-6f);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar pedal release catches a delayed legato voice", "[guitar-lifecycle]")
{
    GuitarProcessor processor;
    prepareLifecycleTest (processor);
    setRealValue (processor, "legato", 1.0f);
    setRealValue (processor, "double", 1.0f);
    const auto audio = renderMidi (processor, {
        { 0, juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) },
        { 1000, juce::MidiMessage::noteOn (1, 54, (juce::uint8) 110) },
        { 1100, juce::MidiMessage::controllerEvent (1, 64, 127) },
        { 1101, juce::MidiMessage::noteOff (1, 54) },
        { 2000, juce::MidiMessage::controllerEvent (1, 64, 0) },
        { 2001, juce::MidiMessage::noteOff (1, 52) } });
    CHECK (tailRms (audio, 6000) < 1.0e-5);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar accepts note-off and panic in empty host callbacks", "[guitar-lifecycle]")
{
    for (bool panic : { false, true })
    {
        GuitarProcessor processor;
        prepareLifecycleTest (processor);
        setRealValue (processor, "double", 1.0f);
        processMidiBlock (processor, { juce::MidiMessage::noteOn (1, 52, (juce::uint8) 110) });
        juce::AudioBuffer<float> empty (2, 0);
        juce::MidiBuffer midi;
        midi.addEvent (panic ? juce::MidiMessage::controllerEvent (1, 120, 0)
                            : juce::MidiMessage::noteOff (1, 52), 0);
        processor.processBlock (empty, midi);
        const auto tail = renderMidi (processor, {});
        CHECK (tailRms (tail, panic ? 0 : 4800) < 1.0e-5);
    }
}

TEST_CASE ("Guitar chord shapes expand a root without wrapping or duplicating")
{
    using namespace dishsoap::dsp;
    std::array<int, maxGuitarChordTones> tones {};

    SECTION ("off yields the root alone, so callers need no special case")
    {
        CHECK (expandGuitarChord (60, guitarChordOff, tones.data(), (int) tones.size()) == 1);
        CHECK (tones[0] == 60);
    }

    SECTION ("a power chord is root and fifth, and nothing else")
    {
        const int n = expandGuitarChord (40, guitarChordPower5, tones.data(), (int) tones.size());
        REQUIRE (n == 2);
        CHECK (tones[0] == 40);
        CHECK (tones[1] == 47);
    }

    SECTION ("shapes carry the intervals they claim")
    {
        CHECK (expandGuitarChord (60, guitarChordPower5Octave, tones.data(), 4) == 3);
        CHECK (tones[2] == 72);
        REQUIRE (expandGuitarChord (60, guitarChordMajor, tones.data(), 4) == 4);
        CHECK (tones[1] == 64);
        REQUIRE (expandGuitarChord (60, guitarChordMinor, tones.data(), 4) == 4);
        CHECK (tones[1] == 63);
        REQUIRE (expandGuitarChord (60, guitarChordSus4, tones.data(), 4) == 4);
        CHECK (tones[1] == 65);
    }

    SECTION ("tones past the top of MIDI are dropped, never wrapped")
    {
        // Wrapping would sound a note nobody asked for, in the wrong octave.
        const int n = expandGuitarChord (125, guitarChordMajor, tones.data(), (int) tones.size());
        for (int i = 0; i < n; ++i)
            CHECK (tones[i] <= 127);
        CHECK (n < 4);
    }

    SECTION ("invalid input is refused rather than half-written")
    {
        CHECK (expandGuitarChord (-1, guitarChordMajor, tones.data(), 4) == 0);
        CHECK (expandGuitarChord (128, guitarChordMajor, tones.data(), 4) == 0);
        CHECK (expandGuitarChord (60, guitarChordMajor, nullptr, 4) == 0);
        CHECK (expandGuitarChord (60, guitarChordMajor, tones.data(), 0) == 0);
    }
}

TEST_CASE_METHOD (GuitarJuceFixture, "Guitar chord mode voices one root across more strings")
{
    constexpr int sampleRate = 48000, blockSize = 128;

    auto voicedStringsFor = [&] (int chordShape, int rootNote)
    {
        GuitarProcessor processor;
        setRealValue (processor, "chord", (float) chordShape);
        setRealValue (processor, "humanize", 0.0f);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        block.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, rootNote, 0.8f), 0);
        processor.processBlock (block, midi);
        return processor.uiVoicedNoteCount.load();
    };

    const int single = voicedStringsFor (dsp::guitarChordOff, 40);
    const int power  = voicedStringsFor (dsp::guitarChordPower5, 40);
    const int major  = voicedStringsFor (dsp::guitarChordMajor, 40);

    CHECK (single == 1);
    CHECK (power > single);
    CHECK (major >= power);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Releasing a chord root silences the tones it generated")
{
    constexpr int sampleRate = 48000, blockSize = 128;
    GuitarProcessor processor;
    setRealValue (processor, "chord", (float) dsp::guitarChordMajor);
    setRealValue (processor, "decay", 8.0f);      // would ring for a long time
    setRealValue (processor, "release", 0.025f);  // but a real release is quick
    processor.prepareToPlay (sampleRate, blockSize);

    auto render = [&] (const juce::MidiBuffer& midi, int samples)
    {
        float peak = 0.0f;
        for (int position = 0; position < samples; position += blockSize)
        {
            const int count = std::min (blockSize, samples - position);
            juce::AudioBuffer<float> block (2, count);
            block.clear();
            juce::MidiBuffer forBlock;
            if (position == 0) forBlock = midi;
            processor.processBlock (block, forBlock);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < count; ++i)
                    peak = std::max (peak, std::abs (block.getSample (c, i)));
        }
        return peak;
    };

    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 45, 0.9f), 0);
    const float sounding = render (on, sampleRate / 2);
    CHECK (sounding > 0.001f);

    // Only the ROOT is released. The generated tones have no note-off of their
    // own, so if they were not tied to the root they would ring on for the full
    // 8s decay - the failure this guards.
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 45), 0);
    render (off, sampleRate / 4);
    const float afterRelease = render (juce::MidiBuffer(), sampleRate / 4);
    CHECK (afterRelease < sounding * 0.2f);
}

TEST_CASE_METHOD (GuitarJuceFixture, "Chord mode leaves an already-polyphonic part alone")
{
    constexpr int sampleRate = 48000, blockSize = 128;
    GuitarProcessor processor;
    setRealValue (processor, "chord", (float) dsp::guitarChordMajor);
    processor.prepareToPlay (sampleRate, blockSize);

    juce::AudioBuffer<float> block (2, blockSize);
    block.clear();
    juce::MidiBuffer midi;
    // Three notes played together are what the part meant; expanding them would
    // rewrite existing MIDI.
    midi.addEvent (juce::MidiMessage::noteOn (1, 40, 0.8f), 0);
    midi.addEvent (juce::MidiMessage::noteOn (1, 47, 0.8f), 0);
    midi.addEvent (juce::MidiMessage::noteOn (1, 52, 0.8f), 0);
    processor.processBlock (block, midi);
    CHECK (processor.uiInputNoteCount.load() == 3);
}

TEST_CASE_METHOD (GuitarJuceFixture, "A drop tuning refrets a chord without transposing it")
{
    constexpr int sampleRate = 48000, blockSize = 128;

    auto voicedFor = [&] (int tuning)
    {
        GuitarProcessor processor;
        setRealValue (processor, "chord", (float) dsp::guitarChordPower5);
        setRealValue (processor, "tuning", (float) tuning);
        processor.prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> block (2, blockSize);
        block.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 40, 0.8f), 0);
        processor.processBlock (block, midi);
        return processor.uiVoicedNoteCount.load();
    };

    // The shape is intervals in pitch, not a fret pattern, so Drop D plays the
    // same two pitches as Standard - it just fingers them differently. A fixed
    // fret shape would have silently transposed the part.
    CHECK (voicedFor (0) == voicedFor (1));
}
