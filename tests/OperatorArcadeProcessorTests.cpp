#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/operatorarcade/OperatorArcade.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <thread>
#include <tuple>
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

    void setParameter (OperatorArcadeProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    Result render (OperatorArcadeProcessor& processor, int total, int blockSize,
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

    std::vector<float> renderSimplePatch (int algorithm)
    {
        OperatorArcadeProcessor processor;
        for (int op = 1; op <= OperatorArcadeProcessor::operatorCount; ++op)
        {
            const auto prefix = "op" + juce::String (op);
            setParameter (processor, prefix + "Level", op == 1 ? .82f : 0.0f);
            setParameter (processor, prefix + "Amount", op == 1 ? 0.0f : 2.4f);
            setParameter (processor, prefix + "Route", 0.0f);
        }
        if (algorithm == 1)
        {
            setParameter (processor, "op2Route", 1.0f);
            setParameter (processor, "op2Ratio", 2.0f);
            setParameter (processor, "op2Amount", 4.2f);
        }
        else if (algorithm == 2)
        {
            setParameter (processor, "op2Route", 1.0f);
            setParameter (processor, "op3Route", 2.0f);
            setParameter (processor, "op2Ratio", 1.414f);
            setParameter (processor, "op3Ratio", 5.0f);
            setParameter (processor, "op2Amount", 6.0f);
            setParameter (processor, "op3Amount", 5.0f);
        }
        setParameter (processor, "chorus", 0.0f);
        setParameter (processor, "delay", 0.0f);
        setParameter (processor, "reverb", 0.0f);
        setParameter (processor, "motionDepth", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 18000, 128, {{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    }

    // Long-term magnitude spectrum of a held note: 32768-point Hann frames,
    // half overlapped from 0.25 s on, zero-padded to 131072 points (0.37 Hz
    // bins) and power-averaged, so the slow motion LFO and the decays of the
    // modulators average out the way they do for a listener.
    constexpr int spectrumOrder = 17, spectrumSize = 1 << spectrumOrder, frameSize = 1 << 15;
    constexpr double binHz = rate / spectrumSize;

    std::vector<double> longTermSpectrum (const Result& note)
    {
        juce::dsp::FFT fft (spectrumOrder);
        std::vector<float> frame (2 * spectrumSize);
        std::vector<double> power (spectrumSize / 2 + 1, 0.0);
        for (size_t start = (size_t) (.25 * rate); start + frameSize <= note.left.size(); start += frameSize / 2)
        {
            std::fill (frame.begin(), frame.end(), 0.0f);
            for (size_t index = 0; index < (size_t) frameSize; ++index)
                frame[index] = .5f * (note.left[start + index] + note.right[start + index]) * (float) (.5 - .5
                    * std::cos (juce::MathConstants<double>::twoPi * (double) index / frameSize));
            fft.performFrequencyOnlyForwardTransform (frame.data(), true);
            for (size_t bin = 0; bin < power.size(); ++bin)
                power[bin] += (double) frame[bin] * frame[bin];
        }
        for (auto& value : power) value = std::sqrt (value);
        return power;
    }

    // The strongest bin in [low, high] and its frequency, refined by a parabola
    // through the log magnitude of the bins around it.
    std::pair<size_t, double> partialPeak (const std::vector<double>& spectrum, size_t low, size_t high)
    {
        const auto peak = (size_t) (std::max_element (spectrum.begin() + (long) low, spectrum.begin() + (long) high + 1)
                                    - spectrum.begin());
        const double a = std::log (spectrum[peak - 1]), b = std::log (spectrum[peak]), c = std::log (spectrum[peak + 1]);
        return { peak, ((double) peak + .5 * (a - c) / (a - 2.0 * b + c)) * binHz };
    }

    // The pitch a listener names for a harmonic tone, by subharmonic summation
    // (Hermes 1988): the candidate whose first ten harmonics, weighted .84^(k-1),
    // gather the most square-rooted magnitude. Unlike the strongest FFT peak it
    // gets the octave right when a higher partial outweighs the fundamental,
    // and it hears the half-note sidebands of a 0.5 ratio as an octave down.
    // Candidates span two octaves below to a twelfth above the written note.
    // The summation's maximum sits on a bin, a few cents coarse at C3, so the
    // pitch returned is the same weighted mean of each harmonic it found
    // (located by partialPeak()) divided by its number.
    double perceivedPitch (const std::vector<double>& spectrum, double written)
    {
        const double loudest = *std::max_element (spectrum.begin(), spectrum.end());
        auto magnitude = [&] (double hz)
        {
            const double position = hz / binHz;
            const auto bin = (size_t) position;
            if (bin + 1 >= spectrum.size()) return 0.0;
            const double fraction = position - (double) bin;
            return std::sqrt ((spectrum[bin] * (1.0 - fraction) + spectrum[bin + 1] * fraction) / loudest);
        };
        auto score = [&] (double f0)
        {
            double sum = 0.0, weight = 1.0;
            for (int harmonic = 1; harmonic <= 10; ++harmonic, weight *= .84)
                sum += weight * magnitude (harmonic * f0);
            return sum;
        };
        double coarse = written, bestScore = -1.0;
        for (int cents = -2400; cents <= 1900; ++cents)
        {
            const double candidate = written * std::exp2 (cents / 1200.0);
            if (const double value = score (candidate); value > bestScore)
            {
                bestScore = value;
                coarse = candidate;
            }
        }

        double sum = 0.0, weights = 0.0, weight = 1.0;
        for (int harmonic = 1; harmonic <= 10; ++harmonic, weight *= .84)
        {
            const auto low = (size_t) (harmonic * coarse * .995 / binHz);
            const auto high = (size_t) (harmonic * coarse * 1.005 / binHz);
            if (high + 2 >= spectrum.size()) break;
            const auto [peak, hz] = partialPeak (spectrum, low, high);
            // Only real partials: a window edge or a level 40 dB down is a
            // missing harmonic (the hollow programs have only odd ones).
            if (peak == low || peak == high || spectrum[peak] < loudest * .01) continue;
            const double partialWeight = weight * std::sqrt (spectrum[peak] / loudest);
            sum += partialWeight * hz / harmonic;
            weights += partialWeight;
        }
        return weights > 0.0 ? sum / weights : coarse;
    }

    // The bell banks (algorithms 5 and 7) are deliberately inharmonic, so no
    // harmonic series names their pitch; their reference is the ratio-1
    // carrier partial. This is the strongest peak within a semitone of the
    // note, with its level relative to the loudest partial so the test can
    // see it is a reference partial and not a leftover.
    std::pair<double, double> carrierPartial (const std::vector<double>& spectrum, double written)
    {
        const auto [peak, hz] = partialPeak (spectrum, (size_t) (written * std::exp2 (-1.0 / 12.0) / binHz),
                                             (size_t) (written * std::exp2 (1.0 / 12.0) / binHz));
        const double loudest = *std::max_element (spectrum.begin() + (long) (30.0 / binHz), spectrum.end());
        return { hz, juce::Decibels::gainToDecibels (spectrum[peak] / loudest) };
    }

    // Every parameter but the trigger itself, normalised.
    std::vector<float> parameterValues (OperatorArcadeProcessor& processor)
    {
        std::vector<float> values;
        for (auto* parameter : processor.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);
                withId != nullptr && withId->paramID != "mutateTrigger")
                values.push_back (parameter->getValue());
        return values;
    }

    bool samePatch (const std::vector<float>& a, const std::vector<float>& b)
    {
        return a.size() == b.size()
            && std::equal (a.begin(), a.end(), b.begin(), [] (float x, float y) { return std::abs (x - y) < 1.0e-5f; });
    }

    // Mutate Trigger hands its work to the processor's 30 Hz message-thread
    // timer, so the test runs the message loop (a generous 3 s at most).
    template <typename Done>
    void runMessageLoopUntil (Done&& done, int milliseconds = 3000)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) milliseconds;
        while (! done() && juce::Time::getMillisecondCounter() < end)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
    }

    void runMessageLoopFor (int milliseconds)
    {
        runMessageLoopUntil ([] { return false; }, milliseconds);
    }
}

TEST_CASE ("Operator Arcade accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Operator Arcade factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init Arcade");
    CHECK (names.getProgramName (31) == "Final Continue");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        OperatorArcadeProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 257);
        const auto result = render (processor, 50000, 257, phrase());
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-7);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("Operator Arcade routing algorithms create distinct spectra")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto parallel = renderSimplePatch (0);
    const auto stack = renderSimplePatch (1);
    const auto cascade = renderSimplePatch (2);
    CHECK (difference (parallel, stack) > .001);
    CHECK (difference (parallel, cascade) > .001);
    CHECK (difference (stack, cascade) > .001);
}

TEST_CASE ("Operator ratio and modulation index change the generated source")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (float ratio, float amount)
    {
        OperatorArcadeProcessor processor;
        setParameter (processor, "op2Route", 1.0f);
        setParameter (processor, "op2Ratio", ratio);
        setParameter (processor, "op2Amount", amount);
        setParameter (processor, "chorus", 0.0f);
        setParameter (processor, "delay", 0.0f);
        setParameter (processor, "reverb", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 18000, 128,
                       {{0,juce::MidiMessage::noteOn(1,64,.9f)}}).left;
    };
    CHECK (difference (make (1.0f, 2.0f), make (5.0f, 2.0f)) > .001);
    CHECK (difference (make (2.0f, .3f), make (2.0f, 9.0f)) > .001);
}

TEST_CASE ("Mutation changes unlocked operators and preserves locked operators")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor processor;
    setParameter (processor, "mutation", 1.0f);
    setParameter (processor, "seed", 4812.0f);
    setParameter (processor, "op1Lock", 1.0f);
    setParameter (processor, "op1Ratio", 3.25f);
    setParameter (processor, "op1Amount", 2.75f);
    setParameter (processor, "op2Lock", 0.0f);
    setParameter (processor, "op2Ratio", 1.0f);
    setParameter (processor, "op2Amount", .2f);
    processor.mutatePatch();
    CHECK (processor.getState().getRawParameterValue ("op1Ratio")->load() == Approx (3.25f));
    CHECK (processor.getState().getRawParameterValue ("op1Amount")->load() == Approx (2.75f));
    const auto newRatio = processor.getState().getRawParameterValue ("op2Ratio")->load();
    const auto newAmount = processor.getState().getRawParameterValue ("op2Amount")->load();
    CHECK ((newRatio != Approx (1.0f) || newAmount != Approx (.2f)));
    CHECK (processor.getState().getRawParameterValue ("seed")->load() == Approx (4813.0f));
}

TEST_CASE ("Sustain holds voices and panic releases them")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor processor;
    for (int op = 1; op <= OperatorArcadeProcessor::operatorCount; ++op)
        setParameter (processor, "op" + juce::String (op) + "Release", .01f);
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
        OperatorArcadeProcessor processor;
        setParameter (processor, "motionDepth", .5f);
        processor.prepareToPlay (rate, 128);
        std::vector<Event> events {{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if (expression)
        {
            events.push_back ({2500,juce::MidiMessage::pitchWheel (1, 12288)});
            events.push_back ({2500,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,74,118)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render (processor, 20000, 128, events).left;
    };
    CHECK (difference (make (false), make (true)) > .001);
}

TEST_CASE ("Operator Arcade is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor small, large;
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

TEST_CASE ("Operator Arcade recalls routing locks operators and master controls")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    std::vector<std::pair<juce::String, float>> values;
    for (int op = 1; op <= OperatorArcadeProcessor::operatorCount; ++op)
    {
        const auto prefix = "op" + juce::String (op);
        values.insert (values.end(), {
            {prefix+"Ratio",.5f+(float)op*.61f},{prefix+"Level",.09f*(float)op},
            {prefix+"Route",(float)(op%7)},{prefix+"Amount",.8f*(float)op},
            {prefix+"Attack",.02f*(float)op},{prefix+"Decay",.3f*(float)op},
            {prefix+"Sustain",.1f*(float)op},{prefix+"Release",.22f*(float)op},
            {prefix+"Velocity",.11f*(float)op},{prefix+"Lock",(float)(op&1)}
        });
    }
    values.insert (values.end(), {
        {"pitchRange",3},{"brightness",.81f},{"motionRate",4.2f},{"motionDepth",.63f},
        {"cutoff",8274},{"resonance",.72f},{"drive",.66f},{"chorus",.52f},
        {"delay",.47f},{"reverb",.58f},{"width",.91f},{"phaseSpread",.74f},
        {"output",-8.3f},{"mutation",.69f},{"seed",7891}
    });
    OperatorArcadeProcessor source;
    for (const auto& value : values) setParameter (source, value.first, value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation (stateBlock);
    OperatorArcadeProcessor restored;
    restored.setStateInformation (stateBlock.getData(), (int) stateBlock.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Dense cyclic FM remains stable at production sample rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        OperatorArcadeProcessor processor;
        for (int op = 1; op <= OperatorArcadeProcessor::operatorCount; ++op)
        {
            const auto prefix = "op" + juce::String (op);
            setParameter (processor, prefix + "Level", .84f);
            setParameter (processor, prefix + "Route", (float) (op % 6 + 1));
            setParameter (processor, prefix + "Amount", 12.0f);
            setParameter (processor, prefix + "Ratio", 9.0f + (float) op);
        }
        setParameter (processor, "drive", 1.0f);
        setParameter (processor, "resonance", 1.0f);
        setParameter (processor, "output", 6.0f);
        processor.prepareToPlay (sampleRate, 257);
        std::vector<Event> events;
        for (int note = 28; note < 100; ++note)
        {
            events.push_back ({(note - 28) * 7, juce::MidiMessage::noteOn (1, note, 1.0f)});
            events.push_back ({(int) (sampleRate * .48) + (note - 28) * 4,
                               juce::MidiMessage::noteOff (1, note)});
        }
        const auto result = render (processor, (int) sampleRate, 257, events);
        INFO (sampleRate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
        CHECK (result.energy > 1.0e-7);
    }
}

TEST_CASE ("Every Operator Arcade factory program sounds at the written note")
{
    // C3, C4 and C5 held for 5 s on every program as loaded (the chorus, echo
    // and room are pitch-neutral). Harmonic programs are named by subharmonic
    // summation; the bells by their carrier partial, which must also stand
    // within 10 dB of their loudest partial to be the reference. All measure
    // within 2 cents; 5 cents leaves room for the estimators. The bank
    // generator used to detune carriers and their direct modulators by up to
    // 2.7 % (about 40 cents) and leave 0.5 ratios that sounded an octave low
    // or, with harder modulation, a fifth high.
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor names;
    std::cout << "Operator Arcade, cents from the written note (C3 C4 C5):\n";
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        const bool bell = program % 8 == 5 || program % 8 == 7;   // algorithms 5 and 7
        auto line = juce::String (program).paddedLeft (' ', 4) + "  "
                  + names.getProgramName (program).paddedRight (' ', 18) + (bell ? "carrier " : "SHS     ");
        for (int note : { 48, 60, 72 })
        {
            OperatorArcadeProcessor processor;
            processor.setCurrentProgram (program);
            processor.prepareToPlay (rate, 256);
            const auto held = render (processor, (int) (5.0 * rate), 256,
                                      {{0, juce::MidiMessage::noteOn (1, note, .8f)}});
            const auto spectrum = longTermSpectrum (held);
            const double written = juce::MidiMessage::getMidiNoteInHertz (note);
            double hz = 0.0, carrierLevel = 0.0;
            if (bell)
                std::tie (hz, carrierLevel) = carrierPartial (spectrum, written);
            else
                hz = perceivedPitch (spectrum, written);
            const double cents = 1200.0 * std::log2 (hz / written);
            line << juce::String (cents, 1).paddedLeft (' ', 9);
            INFO (program << ": " << names.getProgramName (program) << ", note " << note << " sounds "
                          << cents << " cents off" << (bell ? ", carrier at " + juce::String (carrierLevel, 1) + " dB" : ""));
            CHECK (std::abs (cents) < 5.0);
            if (bell) CHECK (carrierLevel > -10.0);
        }
        std::cout << line << '\n';
    }
}

TEST_CASE ("Mutate Trigger mutates like the Mutate button, on its rising edge only")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor button, trigger;
    for (auto* processor : { &button, &trigger })
    {
        processor->setCurrentProgram (12);
        setParameter (*processor, "mutation", .8f);
    }
    const auto original = parameterValues (trigger);
    button.mutatePatch();
    REQUIRE_FALSE (samePatch (parameterValues (button), original));

    // On: one mutation, run later on the message thread, never inside the
    // parameter callback (the audio thread, or the middle of a host's change).
    setParameter (trigger, "mutateTrigger", 1.0f);
    CHECK (samePatch (parameterValues (trigger), original));
    runMessageLoopUntil ([&] { return ! samePatch (parameterValues (trigger), original); });
    CHECK (samePatch (parameterValues (trigger), parameterValues (button)));

    // Staying On, then Off, does nothing more.
    runMessageLoopFor (150);
    const auto mutated = parameterValues (trigger);
    CHECK (samePatch (mutated, parameterValues (button)));
    setParameter (trigger, "mutateTrigger", 0.0f);
    runMessageLoopFor (150);
    CHECK (samePatch (parameterValues (trigger), mutated));

    // Automation moves it on the audio thread: the next press is still one
    // mutation on the message thread, the same as a second click.
    std::thread automation ([&trigger]
    {
        if (auto* parameter = trigger.getState().getParameter ("mutateTrigger"))
            parameter->setValueNotifyingHost (1.0f);
    });
    automation.join();
    button.mutatePatch();
    runMessageLoopUntil ([&] { return ! samePatch (parameterValues (trigger), mutated); });
    CHECK (samePatch (parameterValues (trigger), parameterValues (button)));
}

TEST_CASE ("A patch saved with Mutate Trigger on reloads without mutating")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor source;
    source.setCurrentProgram (20);
    const auto factory = parameterValues (source);
    setParameter (source, "mutateTrigger", 1.0f);
    runMessageLoopUntil ([&] { return ! samePatch (parameterValues (source), factory); });
    juce::MemoryBlock saved;
    source.getStateInformation (saved);
    const auto expected = parameterValues (source);
    REQUIRE_FALSE (samePatch (expected, factory));

    OperatorArcadeProcessor restored;
    restored.setStateInformation (saved.getData(), (int) saved.getSize());
    runMessageLoopFor (150);
    CHECK (restored.getState().getRawParameterValue ("mutateTrigger")->load() > .5f);
    CHECK (samePatch (parameterValues (restored), expected));

    // The restored trigger still works: Off, then On mutates.
    setParameter (restored, "mutateTrigger", 0.0f);
    setParameter (restored, "mutateTrigger", 1.0f);
    runMessageLoopUntil ([&] { return ! samePatch (parameterValues (restored), expected); });
    CHECK_FALSE (samePatch (parameterValues (restored), expected));
}

TEST_CASE ("Mutation leaves every carrier on a musical ratio")
{
    // The blend toward a random musical ratio stops part way (1 toward 3 at a
    // .35 amount is 1.7), which on a carrier sounded between notes.
    static constexpr std::array<float, 16> musical {{ .25f,.5f,.75f,1,1.25f,1.5f,2,2.5f,3,4,5,6,7,8,12,16 }};
    juce::ScopedJuceInitialiser_GUI initialise;
    for (int program = 0; program < 32; program += 3)
    {
        OperatorArcadeProcessor processor;
        processor.setCurrentProgram (program);
        auto& state = processor.getState();
        for (int round = 1; round <= 12; ++round)
        {
            processor.mutatePatch();
            for (int op = 1; op <= OperatorArcadeProcessor::operatorCount; ++op)
            {
                const auto prefix = "op" + juce::String (op);
                if (state.getRawParameterValue (prefix + "Route")->load() > .5f) continue;
                const float ratio = state.getRawParameterValue (prefix + "Ratio")->load();
                INFO ("program " << program << ", mutation " << round << ", carrier " << op << " ratio " << ratio);
                CHECK (std::any_of (musical.begin(), musical.end(),
                                    [ratio] (float value) { return std::abs (value - ratio) < .0005f; }));
            }
        }
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("OperatorArcade hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OperatorArcadeProcessor processor;
    checkHardMidiPanic (processor);
}
