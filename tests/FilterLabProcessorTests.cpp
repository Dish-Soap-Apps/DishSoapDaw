#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/filterlab/FilterLab.h"
#include "SongTransport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setRealValue (FilterLabProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Stats
    {
        bool finite = true;
        float peak = 0.0f;
        double energy = 0.0;
        double dc = 0.0;
    };

    Stats renderSignal (FilterLabProcessor& processor, int totalSamples, int blockSize,
                        bool feedSignal = true)
    {
        Stats stats;
        juce::MidiBuffer midi;
        std::uint32_t random = 0x464c4142u;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            audio.clear();
            if (feedSignal)
                for (int sample = 0; sample < count; ++sample)
                {
                    random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                    const float noise = (float) (random & 0x00ffffffu) / 8388608.0f - 1.0f;
                    const int absolute = position + sample;
                    const double time = (double) absolute / sampleRate;
                    const float value = 0.14f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 137.0 * time)
                        + 0.08f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 1831.0 * time)
                        + noise * 0.025f;
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, value * 0.82f);
                }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value;
                    stats.dc += value;
                }
        }
        stats.dc /= (double) totalSamples * 2.0;
        return stats;
    }

    std::vector<float> renderDeterministic (int blockSize)
    {
        FilterLabProcessor processor;
        processor.setCurrentProgram (15); // Polymetric Glass exercises LFO, steps and comb.
        processor.prepareToPlay (sampleRate, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> result (48000);
        for (int position = 0; position < (int) result.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) result.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = 0.17f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 311.0 * absolute / sampleRate);
                audio.setSample (0, sample, value);
                audio.setSample (1, sample, value * 0.76f);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }

    std::vector<float> renderMorph (float morph)
    {
        FilterLabProcessor processor;
        setRealValue (processor, "cutoff", 900.0f);
        setRealValue (processor, "resonance", 0.5f);
        setRealValue (processor, "morph", morph);
        setRealValue (processor, "drive", 0.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 0.0f);
        processor.prepareToPlay (sampleRate, 256);
        juce::AudioBuffer<float> audio (2, 24000);
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            const double time = (double) sample / sampleRate;
            const float value = 0.14f * (float) std::sin (
                juce::MathConstants<double>::twoPi * 120.0 * time)
                + 0.14f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 900.0 * time)
                + 0.14f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 6200.0 * time);
            audio.setSample (0, sample, value);
            audio.setSample (1, sample, value);
        }
        juce::MidiBuffer midi;
        processor.processBlock (audio, midi);
        std::vector<float> result ((size_t) audio.getNumSamples());
        std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + audio.getNumSamples(),
                   result.begin());
        return result;
    }

    // A step-sequenced setting with nothing else moving the cutoff, so the
    // output depends only on the input and on which step is playing.
    void sequenceOnly (FilterLabProcessor& processor)
    {
        setRealValue (processor, "cutoff", 900.0f);
        setRealValue (processor, "resonance", 0.4f);
        setRealValue (processor, "envAmount", 0.0f);
        setRealValue (processor, "lfoDepth", 0.0f);
        setRealValue (processor, "stereo", 0.0f);
        setRealValue (processor, "stepRate", 2.0f);   // 1/16
        setRealValue (processor, "stepDepth", 4.0f);
        const std::array<float, FilterLabProcessor::stepCount> steps {
            -1.0f, 0.6f, -0.3f, 1.0f, 0.1f, -0.8f, 0.4f, -0.5f };
        for (int step = 0; step < FilterLabProcessor::stepCount; ++step)
            setRealValue (processor, "step" + juce::String (step + 1), steps[(size_t) step]);
    }

    float songInput (juce::int64 position)
    {
        const double time = (double) position / sampleRate;
        return 0.12f * (float) std::sin (juce::MathConstants<double>::twoPi * 110.0 * time)
             + 0.12f * (float) std::sin (juce::MathConstants<double>::twoPi * 470.0 * time)
             + 0.10f * (float) std::sin (juce::MathConstants<double>::twoPi * 1930.0 * time)
             + 0.08f * (float) std::sin (juce::MathConstants<double>::twoPi * 5210.0 * time);
    }

    struct SongSample
    {
        juce::int64 song = 0, time = 0;
        float value = 0.0f;
    };

    // While the song plays the input is the song's audio at the song
    // position, so renders that start or loop at different places hear the
    // same thing there; stopped, it simply runs on with render time.
    std::vector<SongSample> renderSong (FilterLabProcessor& processor, SongTransport* song,
                                        juce::int64 samples, int block = 480)
    {
        processor.setPlayHead (song);
        processor.prepareToPlay (sampleRate, block);
        std::vector<SongSample> out;
        juce::MidiBuffer midi;
        for (juce::int64 time = 0; time < samples; time += block)
        {
            const int n = (int) std::min<juce::int64> (block, samples - time);
            if (song != nullptr) song->beginBlock();
            const juce::int64 start = song != nullptr && song->playing ? song->position : time;
            juce::AudioBuffer<float> audio (2, n);
            for (int i = 0; i < n; ++i)
            {
                audio.setSample (0, i, songInput (start + i));
                audio.setSample (1, i, songInput (start + i));
            }
            processor.processBlock (audio, midi);
            for (int i = 0; i < n; ++i)
                out.push_back ({ start + i, time + i, audio.getSample (0, i) });
            if (song != nullptr) song->endBlock (n);
        }
        processor.setPlayHead (nullptr);
        return out;
    }
}

TEST_CASE ("Filter Lab accepts matching mono stereo and optional sidechain layouts")
{
    FilterLabProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch, sidechain;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.inputBuses.add (juce::AudioChannelSet::disabled());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.inputBuses.add (juce::AudioChannelSet::disabled());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono());
    mismatch.inputBuses.add (juce::AudioChannelSet::disabled());
    mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    sidechain.inputBuses.add (juce::AudioChannelSet::stereo());
    sidechain.inputBuses.add (juce::AudioChannelSet::mono());
    sidechain.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
    CHECK (processor.isBusesLayoutSupported (sidechain));
}

TEST_CASE ("Filter Lab zero mix is a sample-exact wire")
{
    FilterLabProcessor processor;
    setRealValue (processor, "mix", 0.0f);
    setRealValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 256);
    juce::AudioBuffer<float> audio (2, 256);
    std::vector<float> expected (512);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
        {
            const float value = 0.24f * (float) std::sin ((sample + channel * 17) * 0.067);
            audio.setSample (channel, sample, value);
            expected[(size_t) channel * 256 + (size_t) sample] = value;
        }
    juce::MidiBuffer midi;
    processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
            CHECK (audio.getSample (channel, sample)
                   == Approx (expected[(size_t) channel * 256 + (size_t) sample]).margin (1.0e-7f));
}

TEST_CASE ("Every Filter Lab factory program is finite audible and speaker safe")
{
    FilterLabProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (12) == "Eight Step Acid");
    CHECK (names.getProgramName (23) == "Laboratory Failure");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        FilterLabProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257);
        const auto stats = renderSignal (processor, 72000, 257);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.energy > 0.005);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Filter Lab morph produces distinct low band and high responses")
{
    const auto low = renderMorph (0.0f);
    const auto band = renderMorph (0.5f);
    const auto high = renderMorph (1.0f);
    double lowBandDifference = 0.0;
    double bandHighDifference = 0.0;
    for (size_t sample = 1024; sample < low.size(); ++sample)
    {
        lowBandDifference += std::pow ((double) low[sample] - band[sample], 2.0);
        bandHighDifference += std::pow ((double) band[sample] - high[sample], 2.0);
    }
    CHECK (lowBandDifference > 1.0);
    CHECK (bandHighDifference > 1.0);
}

TEST_CASE ("Filter Lab envelope opens the cutoff")
{
    FilterLabProcessor processor;
    setRealValue (processor, "cutoff", 120.0f);
    setRealValue (processor, "envAmount", 5.0f);
    setRealValue (processor, "envAttack", 0.5f);
    setRealValue (processor, "envRelease", 1000.0f);
    processor.prepareToPlay (sampleRate, 128);
    renderSignal (processor, 12000, 128, true);
    CHECK (processor.uiEnvelope.load() > 0.15f);
    CHECK (processor.uiCutoff.load() > 500.0f);
}

TEST_CASE ("Filter Lab external sidechain can drive the envelope independently")
{
    FilterLabProcessor processor;
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.inputBuses.add (juce::AudioChannelSet::stereo());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (processor.setBusesLayout (layout));
    setRealValue (processor, "cutoff", 100.0f);
    setRealValue (processor, "envAmount", 6.0f);
    setRealValue (processor, "envAttack", 0.5f);
    setRealValue (processor, "envRelease", 1000.0f);
    setRealValue (processor, "detector", 1.0f);
    processor.prepareToPlay (sampleRate, 128);

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> audio (4, 12000);
    audio.clear();
    audio.applyGain (2, 0, audio.getNumSamples(), 0.0f);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
    {
        audio.setSample (2, sample, 0.75f);
        audio.setSample (3, sample, 0.60f);
    }
    processor.processBlock (audio, midi);
    CHECK (processor.uiExternalSidechain.load());
    CHECK (processor.uiEnvelope.load() > 0.8f);
    CHECK (processor.uiCutoff.load() > 3000.0f);
}

TEST_CASE ("Filter Lab tuned comb rings after its input stops")
{
    FilterLabProcessor processor;
    setRealValue (processor, "cutoff", 440.0f);
    setRealValue (processor, "resonance", 0.94f);
    setRealValue (processor, "comb", 1.0f);
    setRealValue (processor, "combDamp", 0.1f);
    setRealValue (processor, "mix", 1.0f);
    processor.prepareToPlay (sampleRate, 128);
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> impulse (2, 256);
    impulse.clear();
    impulse.setSample (0, 0, 0.6f);
    impulse.setSample (1, 0, 0.6f);
    processor.processBlock (impulse, midi);
    const auto tail = renderSignal (processor, 24000, 128, false);
    CHECK (tail.finite);
    CHECK (tail.energy > 0.001);
}

TEST_CASE ("Filter Lab modulation remains callback-size invariant")
{
    const auto small = renderDeterministic (64);
    const auto large = renderDeterministic (511);
    REQUIRE (small.size() == large.size());
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Filter Lab stores every filter modulation step and comb control")
{
    FilterLabProcessor source;
    const std::array<std::pair<juce::String, float>, 28> values {{
        { "cutoff", 1783.2f }, { "resonance", 0.83f }, { "morph", 0.64f },
        { "drive", 0.72f }, { "envAmount", -3.4f }, { "envAttack", 17.5f },
        { "envRelease", 743.0f }, { "detector", 1.0f }, { "lfoRate", 4.37f },
        { "lfoDepth", 3.6f }, { "lfoShape", 4.0f }, { "stepRate", 3.0f },
        { "stepDepth", 4.8f }, { "stepSmooth", 0.67f },
        { "step1", -1.0f }, { "step2", -0.7f }, { "step3", -0.4f }, { "step4", -0.1f },
        { "step5", 0.2f }, { "step6", 0.5f }, { "step7", 0.8f }, { "step8", 1.0f },
        { "comb", 0.76f }, { "combTune", -7.25f }, { "combDamp", 0.58f },
        { "stereo", 0.91f }, { "mix", 0.84f }, { "output", -4.2f }
    }};
    for (const auto& value : values) setRealValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (state.getSize() > 0);
    FilterLabProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
    {
        const auto* value = restored.getState().getRawParameterValue (expected.first);
        REQUIRE (value != nullptr);
        CHECK (value->load() == Approx (expected.second).margin (0.0011f));
    }
}

TEST_CASE ("Filter Lab extreme resonance and modulation stay finite at production rates")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        FilterLabProcessor processor;
        setRealValue (processor, "cutoff", 30.0f);
        setRealValue (processor, "resonance", 0.97f);
        setRealValue (processor, "morph", 0.5f);
        setRealValue (processor, "drive", 1.0f);
        setRealValue (processor, "envAmount", 6.0f);
        setRealValue (processor, "lfoRate", 20.0f);
        setRealValue (processor, "lfoDepth", 6.0f);
        setRealValue (processor, "lfoShape", 4.0f);
        setRealValue (processor, "stepDepth", 6.0f);
        setRealValue (processor, "comb", 1.0f);
        setRealValue (processor, "combTune", 24.0f);
        setRealValue (processor, "combDamp", 0.0f);
        setRealValue (processor, "stereo", 1.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 6.0f);
        for (int step = 0; step < FilterLabProcessor::stepCount; ++step)
            setRealValue (processor, "step" + juce::String (step + 1), step % 2 == 0 ? 1.0f : -1.0f);
        processor.prepareToPlay (rate, 257);
        const auto stats = renderSignal (processor, (int) rate, 257);
        INFO (rate);
        CHECK (stats.finite);
        CHECK (stats.energy > 0.001);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Filter Lab steps follow the song position wherever playback starts")
{
    // Step k covers beats [k/4, (k+1)/4) at 1/16, counted from beat 0 and
    // wrapping over the eight steps.
    constexpr juce::int64 beat = 24000;   // samples per beat at 120 BPM
    FilterLabProcessor fromStart, fromLater;
    sequenceOnly (fromStart);
    sequenceOnly (fromLater);
    SongTransport whole, late;
    late.position = 56880;                // 2.37 beats
    const auto reference = renderSong (fromStart, &whole, 6 * beat);
    const auto later = renderSong (fromLater, &late, 6 * beat - 56880);

    // Once the filter has settled the two renders are the same audio.
    float worst = 0.0f, loudest = 0.0f;
    for (const auto& sample : later)
    {
        if (sample.time < 24000) continue;
        const float expected = reference[(size_t) sample.song].value;
        worst = std::max (worst, std::abs (expected - sample.value));
        loudest = std::max (loudest, std::abs (expected));
    }
    CHECK (loudest > 0.05f);
    CHECK (worst < 1.0e-4f);
    // The last sample, song position 143999, is in step 23: index 7.
    CHECK (fromLater.uiStepIndex.load() == 7);
}

TEST_CASE ("Filter Lab steps follow a loop jump back to the loop start")
{
    constexpr juce::int64 beat = 24000;
    FilterLabProcessor straight, looped;
    sequenceOnly (straight);
    sequenceOnly (looped);
    SongTransport line, loop;
    loop.loopStart = beat;
    loop.loopEnd = 79200;                 // a 2.3-beat loop: 9.2 steps, not whole cycles
    const auto pass = loop.loopEnd - loop.loopStart;
    const auto reference = renderSong (straight, &line, loop.loopEnd);
    const auto cycled = renderSong (looped, &loop, loop.loopEnd + 2 * pass);

    // Half a second after each jump the looped audio is the song's.
    float worst = 0.0f;
    int compared = 0;
    for (const auto& sample : cycled)
    {
        if (sample.time < loop.loopEnd || (sample.time - loop.loopEnd) % pass < 24000) continue;
        worst = std::max (worst, std::abs (reference[(size_t) sample.song].value - sample.value));
        ++compared;
    }
    CHECK (compared == 2 * (int) (pass - 24000));
    CHECK (worst < 1.0e-4f);
}

TEST_CASE ("Filter Lab steps run free from their own start while the transport is stopped")
{
    FilterLabProcessor noHost, stopped, stoppedElsewhere;
    for (auto* processor : { &noHost, &stopped, &stoppedElsewhere }) sequenceOnly (*processor);
    SongTransport parked, parkedElsewhere;
    parked.playing = parkedElsewhere.playing = false;
    parked.position = 56880;
    parkedElsewhere.position = 189601;
    const auto free = renderSong (noHost, nullptr, 48000);
    const auto held = renderSong (stopped, &parked, 48000);
    const auto heldElsewhere = renderSong (stoppedElsewhere, &parkedElsewhere, 48000);
    REQUIRE (free.size() == held.size());
    REQUIRE (free.size() == heldElsewhere.size());
    float worst = 0.0f;
    for (size_t i = 0; i < free.size(); ++i)
        worst = std::max ({ worst, std::abs (free[i].value - held[i].value),
                            std::abs (free[i].value - heldElsewhere[i].value) });
    CHECK (worst < 1.0e-9f);
    // Free-running at 120 BPM the eight steps take 2 beats from the start:
    // the last sample, 47999, is in step 7.
    CHECK (noHost.uiStepIndex.load() == 7);
}
