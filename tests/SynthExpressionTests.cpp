#include <catch2/catch_test_macros.hpp>

#include "instruments/subsynth/SubSynth.h"
#include "instruments/wavetable/WaveTable.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int renderSamples = 12000;

    template <typename Processor>
    void setRealValue (Processor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void configureTestVoice (SubSynthProcessor& processor)
    {
        processor.setCurrentProgram (0);
        setRealValue (processor, "osc1", 3.0f);
        setRealValue (processor, "osc2", 3.0f);
        setRealValue (processor, "detune", 0.0f);
        setRealValue (processor, "oscmix", 0.0f);
        setRealValue (processor, "cutoff", 18000.0f);
        setRealValue (processor, "reso", 0.0f);
        setRealValue (processor, "fenvamt", 0.0f);
        setRealValue (processor, "aatt", 0.0f);
        setRealValue (processor, "adec", 0.01f);
        setRealValue (processor, "asus", 1.0f);
        setRealValue (processor, "arel", 0.01f);
        setRealValue (processor, "sublevel", 0.0f);
        setRealValue (processor, "noise", 0.0f);
        setRealValue (processor, "glide", 0.0f);
        setRealValue (processor, "level", 0.25f);
    }

    void configureTestVoice (WaveTableProcessor& processor)
    {
        processor.setCurrentProgram (0);
        setRealValue (processor, "table", 0.0f);
        setRealValue (processor, "usertable", 0.0f);
        setRealValue (processor, "position", 0.0f); // Basic frame 0 is a sine
        setRealValue (processor, "unison", 1.0f);
        setRealValue (processor, "detune", 0.0f);
        setRealValue (processor, "width", 0.0f);
        setRealValue (processor, "ftype", 0.0f);
        setRealValue (processor, "cutoff", 18000.0f);
        setRealValue (processor, "reso", 0.0f);
        setRealValue (processor, "fenvamt", 0.0f);
        setRealValue (processor, "aatt", 0.0f);
        setRealValue (processor, "adec", 0.01f);
        setRealValue (processor, "asus", 1.0f);
        setRealValue (processor, "arel", 0.01f);
        setRealValue (processor, "lfodepth", 0.0f);
        setRealValue (processor, "glide", 0.0f);
        setRealValue (processor, "level", 0.25f);
    }

    template <typename Processor>
    std::vector<float> render (Processor& processor, const juce::MidiBuffer& midi)
    {
        processor.prepareToPlay (sampleRate, renderSamples);
        juce::AudioBuffer<float> buffer (2, renderSamples);
        buffer.clear();
        auto events = midi;
        processor.processBlock (buffer, events);
        std::vector<float> result ((size_t) renderSamples);
        std::copy (buffer.getReadPointer (0), buffer.getReadPointer (0) + renderSamples,
                   result.begin());
        return result;
    }

    double rms (const std::vector<float>& audio, int begin, int end)
    {
        double energy = 0.0;
        for (int sample = begin; sample < end; ++sample)
            energy += (double) audio[(size_t) sample] * audio[(size_t) sample];
        return std::sqrt (energy / (double) (end - begin));
    }

    int positiveCrossings (const std::vector<float>& audio, int begin, int end)
    {
        int crossings = 0;
        for (int sample = begin + 1; sample < end; ++sample)
            if (audio[(size_t) sample - 1] <= 0.0f && audio[(size_t) sample] > 0.0f)
                ++crossings;
        return crossings;
    }

    template <typename Processor>
    std::vector<float> renderHeldNote (int pitchWheel = 8192)
    {
        Processor processor;
        configureTestVoice (processor);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::pitchWheel (2, pitchWheel), 0);
        midi.addEvent (juce::MidiMessage::noteOn (2, 57, (juce::uint8) 112), 1);
        return render (processor, midi);
    }

    template <typename Processor>
    void checkPitchBend()
    {
        const auto centre = renderHeldNote<Processor>();
        const auto bent = renderHeldNote<Processor> (16383);
        const int centreCrossings = positiveCrossings (centre, 2000, 10000);
        const int bentCrossings = positiveCrossings (bent, 2000, 10000);
        REQUIRE (centreCrossings > 20);
        const float ratio = (float) bentCrossings / (float) centreCrossings;
        CHECK (ratio > 1.08f);
        CHECK (ratio < 1.16f);
    }

    template <typename Processor>
    void checkMpeBendRange()
    {
        const auto centre = renderHeldNote<Processor>();
        Processor processor;
        configureTestVoice (processor);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (2, 101, 0), 0); // RPN pitch range
        midi.addEvent (juce::MidiMessage::controllerEvent (2, 100, 0), 0);
        midi.addEvent (juce::MidiMessage::controllerEvent (2, 6, 12), 0);  // +/- 12 semitones
        midi.addEvent (juce::MidiMessage::pitchWheel (2, 12288), 0);       // +6 semitones
        midi.addEvent (juce::MidiMessage::noteOn (2, 57, (juce::uint8) 112), 1);
        const auto bent = render (processor, midi);
        const float ratio = (float) positiveCrossings (bent, 2000, 10000)
                          / (float) positiveCrossings (centre, 2000, 10000);
        CHECK (ratio > 1.36f);
        CHECK (ratio < 1.47f);
    }

    template <typename Processor>
    void checkSustain()
    {
        Processor processor;
        configureTestVoice (processor);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 112), 0);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 200);
        midi.addEvent (juce::MidiMessage::noteOff (1, 57), 1800);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 7000);
        const auto audio = render (processor, midi);
        const double held = rms (audio, 3500, 6000);
        const double released = rms (audio, 9000, 11500);
        CHECK (held > 0.01);
        CHECK (released < held * 0.01);
    }

    juce::MidiMessage expressionMessage (int source)
    {
        if (source == (int) dsp::ModSource::modWheel)
            return juce::MidiMessage::controllerEvent (3, 1, 127);
        if (source == (int) dsp::ModSource::pressure)
            return juce::MidiMessage::channelPressureChange (3, 127);
        return juce::MidiMessage::controllerEvent (3, 74, 127);
    }

    template <typename Processor>
    void checkMatrixExpressionSource (dsp::ModSource source)
    {
        Processor plain, expressive;
        configureTestVoice (plain);
        configureTestVoice (expressive);
        for (auto* processor : { &plain, &expressive })
        {
            setRealValue (*processor, "mod1src", (float) source);
            setRealValue (*processor, "mod1dst", (float) dsp::ModDestination::level);
            setRealValue (*processor, "mod1amt", -0.75f);
        }

        juce::MidiBuffer plainMidi, expressiveMidi;
        plainMidi.addEvent (juce::MidiMessage::noteOn (3, 57, (juce::uint8) 112), 1);
        expressiveMidi.addEvent (expressionMessage ((int) source), 0);
        expressiveMidi.addEvent (juce::MidiMessage::noteOn (3, 57, (juce::uint8) 112), 1);
        const auto plainAudio = render (plain, plainMidi);
        const auto expressiveAudio = render (expressive, expressiveMidi);
        const double plainLevel = rms (plainAudio, 3000, 10000);
        const double expressiveLevel = rms (expressiveAudio, 3000, 10000);
        CHECK (plainLevel > 0.01);
        CHECK (expressiveLevel < plainLevel * 0.4);
        CHECK (expressiveLevel > plainLevel * 0.1);
    }
}

TEST_CASE ("Expression state persists independently per MIDI channel")
{
    dsp::ExpressiveSynthesiser synth;
    synth.handleController (2, 1, 127);
    synth.handleController (2, 74, 96);
    synth.handleChannelPressure (2, 64);
    synth.handlePitchWheel (2, 12288);
    synth.handleController (2, 101, 0);
    synth.handleController (2, 100, 0);
    synth.handleController (2, 6, 48);

    CHECK (synth.expressionForChannel (2).modWheel > 0.999f);
    CHECK (synth.expressionForChannel (2).timbre > 0.75f);
    CHECK (synth.expressionForChannel (2).pressure > 0.50f);
    CHECK (synth.expressionForChannel (2).pitchBend > 0.49f);
    CHECK (synth.expressionForChannel (2).bendRangeSemitones > 47.9f);
    CHECK (synth.expressionForChannel (3).modWheel < 0.001f);
    CHECK (synth.expressionForChannel (3).pressure < 0.001f);
}

TEST_CASE ("SubSynth responds to pitch bend and sustain")
{
    checkPitchBend<SubSynthProcessor>();
    checkMpeBendRange<SubSynthProcessor>();
    checkSustain<SubSynthProcessor>();
}

TEST_CASE ("WaveTable responds to pitch bend and sustain")
{
    checkPitchBend<WaveTableProcessor>();
    checkMpeBendRange<WaveTableProcessor>();
    checkSustain<WaveTableProcessor>();
}

TEST_CASE ("SubSynth matrix accepts wheel pressure and MPE timbre")
{
    checkMatrixExpressionSource<SubSynthProcessor> (dsp::ModSource::modWheel);
    checkMatrixExpressionSource<SubSynthProcessor> (dsp::ModSource::pressure);
    checkMatrixExpressionSource<SubSynthProcessor> (dsp::ModSource::timbre);
}

TEST_CASE ("WaveTable matrix accepts wheel pressure and MPE timbre")
{
    checkMatrixExpressionSource<WaveTableProcessor> (dsp::ModSource::modWheel);
    checkMatrixExpressionSource<WaveTableProcessor> (dsp::ModSource::pressure);
    checkMatrixExpressionSource<WaveTableProcessor> (dsp::ModSource::timbre);
}
#include "PluginPanicChecks.h"

TEST_CASE ("SubSynth and WaveTable hard panic at the requested sample", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::SubSynthProcessor sub;
    checkHardMidiPanic (sub);
    dishsoap::WaveTableProcessor wave;
    checkHardMidiPanic (wave);
}

namespace
{
    template <typename Processor>
    void checkSustainAndChannelPanic()
    {
        Processor sustained;
        configureTestVoice (sustained);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, .8f), 0);
        midi.addEvent (juce::MidiMessage::allNotesOff (1), 1000);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 6000);
        const auto held = render (sustained, midi);
        REQUIRE (rms (held, 3000, 5000) > .001);
        REQUIRE (rms (held, 11000, 12000) < 1e-8);

        Processor channels;
        configureTestVoice (channels);
        midi.clear();
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, .8f), 0);
        midi.addEvent (juce::MidiMessage::noteOn (2, 67, .8f), 0);
        midi.addEvent (juce::MidiMessage::allSoundOff (1), 2000);
        midi.addEvent (juce::MidiMessage::allSoundOff (2), 6000);
        const auto split = render (channels, midi);
        REQUIRE (rms (split, 3000, 5000) > .001);
        REQUIRE (rms (split, 6000, 12000) < 1e-8);
    }
}

TEST_CASE ("Shared synth notes-off preserves sustain and panic respects MIDI channels", "[panic][sustain]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    checkSustainAndChannelPanic<SubSynthProcessor>();
    checkSustainAndChannelPanic<WaveTableProcessor>();
}

TEST_CASE ("SubSynth and WaveTable analog/modern upgrades produce lush stereo output and clean editors",
           "[synth][upgrades]")
{
    juce::ScopedJuceInitialiser_GUI initialise;

    // 1. SubSynth: stereo chorus creates true L/R difference; drive/drift + all 33 presets stay finite.
    {
        SubSynthProcessor sub;
        REQUIRE (sub.getNumPrograms() == 33);
        sub.prepareToPlay (48000.0, 256);

        auto renderNote = [&] (int program)
        {
            sub.setCurrentProgram (program);
            sub.prepareToPlay (48000.0, 256);
            juce::AudioBuffer<float> buf (2, 8192);
            buf.clear();
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.85f), 0);
            midi.addEvent (juce::MidiMessage::noteOn (1, 64, 0.85f), 0);
            midi.addEvent (juce::MidiMessage::noteOn (1, 67, 0.85f), 0);
            for (int pos = 0; pos < 8192; pos += 256)
            {
                juce::AudioBuffer<float> chunk (2, 256);
                juce::MidiBuffer slice;
                if (pos == 0) slice = midi;
                sub.processBlock (chunk, slice);
                for (int ch = 0; ch < 2; ++ch)
                    buf.copyFrom (ch, pos, chunk, ch, 0, 256);
            }
            return buf;
        };

        // Init has chorus=0 & drift=0 -> strictly mono (L == R).
        const auto initBuf = renderNote (0);
        double initDiff = 0.0;
        for (int i = 0; i < 8192; ++i)
            initDiff += std::abs (initBuf.getSample (0, i) - initBuf.getSample (1, i));
        CHECK (initDiff < 1.0e-5);

        // "Analog: Juno Pad" (index 28) has drift & stereo chorus -> wide finite stereo!
        const auto junoBuf = renderNote (28);
        double junoDiff = 0.0;
        double junoEnergy = 0.0;
        for (int i = 1024; i < 8192; ++i)
        {
            const float l = junoBuf.getSample (0, i);
            const float r = junoBuf.getSample (1, i);
            REQUIRE (std::isfinite (l));
            REQUIRE (std::isfinite (r));
            junoDiff += std::abs (l - r);
            junoEnergy += (double) l * l + (double) r * r;
        }
        CHECK (junoEnergy > 1.0);
        CHECK (junoDiff / 7168.0 > 0.005);

        // Editor geometry: every rotary knob inside bounds, non-overlapping, dial >= 44 px.
        std::unique_ptr<juce::AudioProcessorEditor> ed (sub.createEditor());
        REQUIRE (ed != nullptr);
        juce::Array<juce::Slider*> knobs;
        for (auto* ch : ed->getChildren())
            if (auto* s = dynamic_cast<juce::Slider*> (ch); s != nullptr && s->isVisible() && s->isRotary())
                knobs.add (s);
        REQUIRE (knobs.size() == 20);
        for (auto* k : knobs)
        {
            CHECK (ed->getLocalBounds().contains (k->getBounds()));
            CHECK (k->getWidth() >= 44);
            CHECK (k->getHeight() - k->getTextBoxHeight() >= 44);
            for (auto* other : knobs)
                if (other != k)
                    CHECK_FALSE (k->getBounds().intersects (other->getBounds()));
        }
    }

    // 2. WaveTable: sub, drive, chorus + all 27 presets stay finite and editor layout stays clean.
    {
        WaveTableProcessor wt;
        REQUIRE (wt.getNumPrograms() == 27);
        wt.setCurrentProgram (22); // "Modern: Wide Supersaw"
        wt.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buf (2, 8192);
        buf.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 48, 0.9f), 0);
        midi.addEvent (juce::MidiMessage::noteOn (1, 55, 0.9f), 0);
        for (int pos = 0; pos < 8192; pos += 256)
        {
            juce::AudioBuffer<float> chunk (2, 256);
            juce::MidiBuffer slice;
            if (pos == 0) slice = midi;
            wt.processBlock (chunk, slice);
            for (int ch = 0; ch < 2; ++ch)
                buf.copyFrom (ch, pos, chunk, ch, 0, 256);
        }
        double sideDiff = 0.0, energy = 0.0;
        for (int i = 1024; i < 8192; ++i)
        {
            const float l = buf.getSample (0, i);
            const float r = buf.getSample (1, i);
            REQUIRE (std::isfinite (l));
            REQUIRE (std::isfinite (r));
            sideDiff += std::abs (l - r);
            energy += (double) l * l + (double) r * r;
        }
        CHECK (energy > 1.0);
        CHECK (sideDiff / 7168.0 > 0.01);

        std::unique_ptr<juce::AudioProcessorEditor> ed (wt.createEditor());
        REQUIRE (ed != nullptr);
        juce::Array<juce::Slider*> knobs;
        for (auto* ch : ed->getChildren())
            if (auto* s = dynamic_cast<juce::Slider*> (ch); s != nullptr && s->isVisible() && s->isRotary())
                knobs.add (s);
        REQUIRE (knobs.size() == 22);
        for (auto* k : knobs)
        {
            CHECK (ed->getLocalBounds().contains (k->getBounds()));
            CHECK (k->getWidth() >= 44);
            CHECK (k->getHeight() - k->getTextBoxHeight() >= 44);
            for (auto* other : knobs)
                if (other != k)
                    CHECK_FALSE (k->getBounds().intersects (other->getBounds()));
        }
    }
}
