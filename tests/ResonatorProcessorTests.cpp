#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/resonator/Resonator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setRealValue (ResonatorProcessor& processor, const juce::String& id, float value)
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

    Stats render (ResonatorProcessor& processor, int totalSamples, int blockSize,
                  bool feedSignal, bool addMidi = false)
    {
        Stats stats;
        std::uint32_t random = 0x52534e38u;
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
                    const float beat = (float) std::exp (-std::fmod (time, 0.25) * 36.0);
                    const float value = beat * (noise * 0.055f + 0.06f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 164.81 * time))
                        + 0.035f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 659.25 * time);
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, value * 0.81f);
                }
            juce::MidiBuffer midi;
            if (addMidi && position == 0)
            {
                midi.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 108), 0);
                midi.addEvent (juce::MidiMessage::noteOn (1, 55, (juce::uint8) 94), 0);
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 88), 0);
            }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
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
        ResonatorProcessor processor;
        processor.setCurrentProgram (11); // Steel Halo: long, bright and fully exercises the bank.
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> result (48000);
        std::uint32_t random = 0xabcdef01u;
        for (int position = 0; position < (int) result.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) result.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                const float noise = ((float) (random & 0xffffu) / 32768.0f - 1.0f) * 0.015f;
                const int absolute = position + sample;
                const float signal = noise + 0.08f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 233.0 * absolute / sampleRate);
                audio.setSample (0, sample, signal);
                audio.setSample (1, sample, signal * 0.73f);
            }
            juce::MidiBuffer midi;
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }

    std::vector<float> renderMaterial (int material)
    {
        ResonatorProcessor processor;
        setRealValue (processor, "material", (float) material);
        setRealValue (processor, "root", 57.0f);
        setRealValue (processor, "chord", 0.0f);
        setRealValue (processor, "decay", 3.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", -6.0f);
        processor.prepareToPlay (sampleRate, 256);
        juce::AudioBuffer<float> audio (2, 24000);
        audio.clear();
        audio.setSample (0, 0, 0.7f);
        audio.setSample (1, 0, 0.7f);
        juce::MidiBuffer midi;
        processor.processBlock (audio, midi);
        std::vector<float> result ((size_t) audio.getNumSamples());
        std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + audio.getNumSamples(), result.begin());
        return result;
    }

    // Excites the bank (a noise burst into the idle voices, or a MIDI pluck) and
    // returns one second of the ring that follows, from 0.1 s on, both channels summed.
    std::vector<float> renderRing (ResonatorProcessor& processor, int midiNote)
    {
        processor.prepareToPlay (sampleRate, 256);
        constexpr int start = 4800, length = 48000;
        std::vector<float> ring;
        std::uint32_t random = 0x7a11c0deu;
        for (int position = 0; position < start + length; position += 256)
        {
            juce::AudioBuffer<float> audio (2, 256);
            audio.clear();
            juce::MidiBuffer midi;
            if (midiNote >= 0 && position == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, midiNote, (juce::uint8) 100), 0);
            for (int sample = 0; midiNote < 0 && sample < 256 && position + sample < 960; ++sample)
            {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                const float noise = ((float) (random & 0xffffu) / 32768.0f - 1.0f) * 0.3f;
                audio.setSample (0, sample, noise);
                audio.setSample (1, sample, noise);
            }
            processor.processBlock (audio, midi);
            for (int sample = 0; sample < 256; ++sample)
                if (position + sample >= start && (int) ring.size() < length)
                    ring.push_back (audio.getSample (0, sample) + audio.getSample (1, sample));
        }
        return ring;
    }

    // Cents from expectedHz to the strongest spectral peak from an octave below to
    // 450 cents above: a Hann-windowed DFT on a cents grid, refined by a parabola.
    // Only the fundamental mode lies in that span in every material (Plate's next
    // mode is 1.59x), so inharmonic plates and bells measure as cleanly as strings.
    double ringCents (const std::vector<float>& ring, double expectedHz)
    {
        const size_t count = ring.size();
        std::vector<double> windowed (count);
        for (size_t index = 0; index < count; ++index)
            windowed[index] = ring[index] * (0.5 - 0.5 * std::cos (
                juce::MathConstants<double>::twoPi * (double) index / (double) (count - 1)));
        auto power = [&] (double cents)
        {
            const double omega = juce::MathConstants<double>::twoPi * expectedHz
                * std::pow (2.0, cents / 1200.0) / sampleRate;
            const double stepRe = std::cos (omega), stepIm = -std::sin (omega);
            double phaseRe = 1.0, phaseIm = 0.0, re = 0.0, im = 0.0;
            for (double value : windowed)
            {
                re += value * phaseRe;
                im += value * phaseIm;
                const double nextRe = phaseRe * stepRe - phaseIm * stepIm;
                phaseIm = phaseRe * stepIm + phaseIm * stepRe;
                phaseRe = nextRe;
            }
            return re * re + im * im;
        };
        auto peak = [&] (double from, double to, double step)
        {
            double best = from, bestPower = -1.0;
            for (double cents = from; cents <= to + 1.0e-9; cents += step)
                if (const double value = power (cents); value > bestPower)
                {
                    best = cents;
                    bestPower = value;
                }
            return best;
        };
        const double coarse = peak (-1200.0, 450.0, 5.0);
        const double fine = peak (coarse - 5.0, coarse + 5.0, 0.25);
        const double below = power (fine - 0.25), at = power (fine), above = power (fine + 0.25);
        const double curve = below - 2.0 * at + above;
        return fine + (std::abs (curve) > 0.0 ? 0.125 * (below - above) / curve : 0.0);
    }
}

TEST_CASE ("Resonator accepts matching mono and stereo effect layouts")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono());
    mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE ("Resonator zero mix is a sample-exact wire")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor processor;
    setRealValue (processor, "mix", 0.0f);
    setRealValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 256);
    juce::AudioBuffer<float> audio (2, 256);
    juce::AudioBuffer<float> expected (2, 256);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
            audio.setSample (channel, sample, 0.23f * (float) std::sin ((sample + channel * 13) * 0.071));
    expected.makeCopyOf (audio);
    juce::MidiBuffer midi;
    processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
            CHECK (audio.getSample (channel, sample) == Approx (expected.getSample (channel, sample)).margin (1.0e-7f));
}

TEST_CASE ("Every Resonator factory program is finite audible and speaker safe")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (14) == "Temple Bell");
    CHECK (names.getProgramName (23) == "Resonance Engine");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        ResonatorProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257);
        const auto stats = render (processor, 72000, 257, true);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.energy > 0.005);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Resonator materials produce genuinely different modal responses")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto string = renderMaterial (0);
    for (int material = 1; material < 4; ++material)
    {
        const auto response = renderMaterial (material);
        double difference = 0.0;
        for (size_t sample = 128; sample < string.size(); ++sample)
            difference += std::pow ((double) string[sample] - response[sample], 2.0);
        INFO (material);
        CHECK (difference > 0.01);
    }
}

TEST_CASE ("Resonator modal tail persists after the exciter stops")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor processor;
    setRealValue (processor, "decay", 10.0f);
    setRealValue (processor, "mix", 1.0f);
    setRealValue (processor, "output", -8.0f);
    processor.prepareToPlay (sampleRate, 128);
    juce::AudioBuffer<float> impulse (2, 128);
    impulse.clear();
    impulse.setSample (0, 0, 0.8f);
    impulse.setSample (1, 0, 0.8f);
    juce::MidiBuffer midi;
    processor.processBlock (impulse, midi);
    const auto tail = render (processor, 24000, 128, false);
    CHECK (tail.finite);
    CHECK (tail.energy > 0.001);
}

TEST_CASE ("MIDI notes pluck and retune the Resonator without audio input")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor processor;
    setRealValue (processor, "mix", 1.0f);
    setRealValue (processor, "pluck", 0.8f);
    processor.prepareToPlay (sampleRate, 128);
    const auto stats = render (processor, 12000, 128, false, true);
    CHECK (stats.finite);
    CHECK (stats.energy > 0.001);
    CHECK (processor.uiMidiActive.load());
    CHECK (processor.uiActiveVoices.load() >= 3);
    CHECK (processor.uiRootHz.load() > 120.0f);
}

TEST_CASE ("A MIDI pluck rings wherever the note lands in the callback")
{
    // Modes are retuned every 16 samples; a note between updates used to lose its pluck.
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    std::vector<double> energies;
    for (int offset = 0; offset < 16; ++offset)
    {
        ResonatorProcessor processor;
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "pluck", 0.8f);
        processor.prepareToPlay (sampleRate, 128);
        juce::AudioBuffer<float> audio (2, 128);
        audio.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 100), 20 + offset);
        processor.processBlock (audio, midi);
        energies.push_back (render (processor, 4800, 128, false).energy);
    }
    const auto [quietest, loudest] = std::minmax_element (energies.begin(), energies.end());
    CHECK (*quietest > 0.001);
    CHECK (*quietest > *loudest * 0.5);
}

TEST_CASE ("Sustain pedal holds released MIDI voices and then returns to idle harmony")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor processor;
    processor.prepareToPlay (sampleRate, 128);
    juce::AudioBuffer<float> audio (2, 128);
    audio.clear();
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 32);
    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 64);
    processor.processBlock (audio, midi);
    CHECK (processor.uiMidiActive.load());
    midi.clear();
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 0);
    processor.processBlock (audio, midi);
    CHECK (processor.uiMidiActive.load());
    render (processor, 120000, 128, false);
    CHECK_FALSE (processor.uiMidiActive.load());
    CHECK (processor.uiActiveVoices.load() >= 1);
}

TEST_CASE ("Resonator modal updates remain callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto small = renderDeterministic (64);
    const auto large = renderDeterministic (511);
    REQUIRE (small.size() == large.size());
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Resonator stores every material performance and output control")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ResonatorProcessor source;
    const std::array<std::pair<juce::String, float>, 15> values {{
        { "material", 3.0f }, { "root", 63.0f }, { "chord", 6.0f },
        { "decay", 13.7f }, { "damping", 0.73f }, { "brightness", 0.81f },
        { "inharmonic", 0.62f }, { "coupling", 0.44f }, { "strike", 0.58f },
        { "body", 0.31f }, { "drive", 0.67f }, { "stereo", 0.92f },
        { "pluck", 0.74f }, { "mix", 0.83f }, { "output", -4.2f }
    }};
    for (const auto& value : values) setRealValue (source, value.first, value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation (stateBlock);
    REQUIRE (stateBlock.getSize() > 0);
    ResonatorProcessor restored;
    restored.setStateInformation (stateBlock.getData(), (int) stateBlock.getSize());
    for (const auto& expected : values)
    {
        const auto* value = restored.getState().getRawParameterValue (expected.first);
        REQUIRE (value != nullptr);
        CHECK (value->load() == Approx (expected.second).margin (0.0011f));
    }
}

TEST_CASE ("Dense MIDI and maximum resonance stay finite at production rates")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        ResonatorProcessor processor;
        setRealValue (processor, "decay", 20.0f);
        setRealValue (processor, "damping", 0.0f);
        setRealValue (processor, "brightness", 1.0f);
        setRealValue (processor, "inharmonic", 1.0f);
        setRealValue (processor, "coupling", 1.0f);
        setRealValue (processor, "strike", 1.0f);
        setRealValue (processor, "drive", 1.0f);
        setRealValue (processor, "pluck", 1.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 6.0f);
        processor.prepareToPlay (rate, 257);
        Stats stats;
        for (int blockIndex = 0; blockIndex < 180; ++blockIndex)
        {
            juce::AudioBuffer<float> audio (2, 257);
            audio.clear();
            juce::MidiBuffer midi;
            for (int event = 0; event < 12; ++event)
            {
                const int note = 24 + (blockIndex * 7 + event * 11) % 72;
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 127), event * 20);
                midi.addEvent (juce::MidiMessage::noteOff (1, note), event * 20 + 12);
            }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value;
                }
        }
        INFO (rate);
        CHECK (stats.finite);
        CHECK (stats.energy > 0.001);
        CHECK (stats.peak <= 1.0001f);
    }
}

TEST_CASE ("Every Resonator factory program rings at its written pitch", "[tuning]")
{
    // Idle voices must ring at Root Note and MIDI voices at the played note. The
    // chord is set to Unison for the idle check so only the root voice rings; the
    // other chord voices are whole semitones above it through the same tuning.
    // In tune means within 5 cents. The bank now measures within 0.1 cent, so 2
    // cents keeps margin for maths differences between platforms while catching
    // the old detunes (Body Size up to 3 semitones, Body Coupling up to several).
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    constexpr double tolerance = 2.0;
    constexpr int playedNote = 57;
    ResonatorProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        ResonatorProcessor idle;
        idle.setCurrentProgram (program);
        setRealValue (idle, "chord", 0.0f);
        const int root = (int) std::round (idle.getState().getRawParameterValue ("root")->load());
        const float body = idle.getState().getRawParameterValue ("body")->load();
        const double idleCents = ringCents (renderRing (idle, -1),
                                            juce::MidiMessage::getMidiNoteInHertz (root));

        ResonatorProcessor played;
        played.setCurrentProgram (program);
        const double playedCents = ringCents (renderRing (played, playedNote),
                                              juce::MidiMessage::getMidiNoteInHertz (playedNote));

        std::cout << "Resonator tuning: " << names.getProgramName (program)
                  << " (body " << juce::String (body, 2) << "): root " << root << " "
                  << juce::String (idleCents, 2) << " cents, MIDI " << playedNote << " "
                  << juce::String (playedCents, 2) << " cents\n";
        INFO (program << ": " << names.getProgramName (program));
        CHECK (std::abs (idleCents) < tolerance);
        CHECK (std::abs (playedCents) < tolerance);
    }
}

TEST_CASE ("Resonator Body Size changes the ring but not its pitch", "[tuning]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    std::array<std::vector<float>, 2> rings;
    for (int index = 0; index < 2; ++index)
    {
        ResonatorProcessor processor;
        setRealValue (processor, "chord", 0.0f);
        setRealValue (processor, "body", (float) index);
        rings[(size_t) index] = renderRing (processor, -1);
        INFO ("body " << index);
        CHECK (std::abs (ringCents (rings[(size_t) index], 110.0)) < 2.0);
    }
    double difference = 0.0, energy = 0.0;
    for (size_t sample = 0; sample < rings[0].size(); ++sample)
    {
        difference += std::pow ((double) rings[0][sample] - rings[1][sample], 2.0);
        energy += std::pow ((double) rings[0][sample], 2.0);
    }
    CHECK (difference > energy * 0.01);
}
