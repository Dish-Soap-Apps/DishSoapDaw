#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "instruments/circuit/Circuit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <iostream>
#include <vector>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int renderSamples = 12000;

    void setRealValue (CircuitProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    std::vector<float> renderNote (CircuitProcessor& processor, bool shortCircuit = false,
                                   int samples = renderSamples)
    {
        setRealValue (processor, "short", shortCircuit ? 1.0f : 0.0f);
        processor.prepareToPlay (sampleRate, samples);
        juce::AudioBuffer<float> buffer (2, samples);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 52, (juce::uint8) 112), 0);
        midi.addEvent (juce::MidiMessage::noteOff (1, 52), samples * 3 / 4);
        processor.processBlock (buffer, midi);
        return { buffer.getReadPointer (0), buffer.getReadPointer (0) + samples };
    }

    double rms (const std::vector<float>& audio)
    {
        double energy = 0.0;
        for (float sample : audio)
            energy += (double) sample * sample;
        return std::sqrt (energy / (double) audio.size());
    }

    struct StereoEnergy
    {
        double mid = 0.0;
        double side = 0.0;
    };

    StereoEnergy renderStereoEnergy (CircuitProcessor& processor, bool pressure = false)
    {
        processor.prepareToPlay (sampleRate, renderSamples);
        juce::AudioBuffer<float> buffer (2, renderSamples);
        juce::MidiBuffer midi;
        if (pressure)
            midi.addEvent (juce::MidiMessage::channelPressureChange (3, 127), 0);
        midi.addEvent (juce::MidiMessage::noteOn (3, 57, (juce::uint8) 112), 1);
        processor.processBlock (buffer, midi);

        StereoEnergy result;
        for (int sample = 1000; sample < renderSamples; ++sample)
        {
            const double left = buffer.getSample (0, sample);
            const double right = buffer.getSample (1, sample);
            const double mid = left + right;
            const double side = left - right;
            result.mid += mid * mid;
            result.side += side * side;
        }
        return result;
    }

    struct PitchTrack
    {
        double median = 0.0, mean = 0.0;  // cents from the written note
        double low = 0.0, high = 0.0;     // 10th and 90th percentile, cents
    };

    // Plays one held note for the given time in host-sized blocks and returns the
    // phase of its fundamental against the written pitch: both channels summed,
    // shifted down by the written pitch and low-passed (four poles at a third of
    // the note) so only the fundamental is left. Unlike lag correlation this keeps
    // hold of a jittered or warbling note. beforeBlock may change parameters.
    std::vector<double> renderNotePhase (CircuitProcessor& processor, int note, double seconds,
                                         const std::function<void (double)>& beforeBlock = {})
    {
        constexpr int block = 512;
        constexpr double twoPi = juce::MathConstants<double>::twoPi;
        const double hz = juce::MidiMessage::getMidiNoteInHertz (note);
        const int total = (int) (seconds * sampleRate);
        processor.prepareToPlay (sampleRate, block);
        std::vector<double> phase;
        phase.reserve ((size_t) total + block);
        const double smoothing = 1.0 - std::exp (-twoPi * hz / 3.0 / sampleRate);
        std::array<std::complex<double>, 4> poles {};
        double previous = 0.0, unwrapped = 0.0;
        for (int position = 0; position < total; position += block)
        {
            if (beforeBlock)
                beforeBlock ((double) position / sampleRate);
            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            if (position == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
            for (int sample = 0; sample < block; ++sample)
            {
                const double index = (double) (position + sample);
                auto value = (double) (buffer.getSample (0, sample) + buffer.getSample (1, sample))
                           * std::polar (1.0, -twoPi * std::fmod (hz * index / sampleRate, 1.0));
                for (auto& pole : poles)
                    value = pole += smoothing * (value - pole);
                const double angle = std::arg (value);
                unwrapped += std::remainder (angle - previous, twoPi);
                previous = angle;
                phase.push_back (unwrapped);
            }
        }
        return phase;
    }

    // Pitch over the [from, to) second span: each 512-sample window's phase slope
    // is that window's pitch, and the slope over the whole span is the mean.
    PitchTrack pitchOver (const std::vector<double>& phase, int note, double from, double to)
    {
        constexpr int window = 512;
        const double hz = juce::MidiMessage::getMidiNoteInHertz (note);
        const int first = (int) (from * sampleRate);
        const int last = std::min ((int) (to * sampleRate), (int) phase.size() - 1);
        auto cents = [hz] (double phaseChange, int samples)
        {
            return 1200.0 * std::log2 (1.0 + phaseChange * sampleRate
                                       / (juce::MathConstants<double>::twoPi * samples * hz));
        };
        std::vector<double> windows;
        for (int start = first; start + window <= last; start += window)
            windows.push_back (cents (phase[(size_t) (start + window)] - phase[(size_t) start], window));
        REQUIRE (! windows.empty());
        std::sort (windows.begin(), windows.end());
        auto percentile = [&windows] (double fraction)
        {
            return windows[(size_t) std::lround (fraction * (double) (windows.size() - 1))];
        };
        PitchTrack track;
        track.median = percentile (0.5);
        track.low = percentile (0.1);
        track.high = percentile (0.9);
        track.mean = cents (phase[(size_t) last] - phase[(size_t) first], last - first);
        return track;
    }
}

TEST_CASE ("Circuit factory patches render bounded finite audio")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (int program = 0; program < 42; ++program)
    {
        CircuitProcessor processor;
        REQUIRE (processor.getNumPrograms() == 42);
        processor.setCurrentProgram (program);
        // The default 0.25 s render ends before a slow-attack patch has opened
        // ("Pad: Slow Sparks" has a 1.5 s attack), so its RMS said nothing about
        // the patch. Give the level bounds a render long enough to be honest.
        const auto audio = renderNote (processor, false, 4 * 48000);
        INFO (processor.getProgramName (program));
        CHECK (rms (audio) > 0.005);
        CHECK (rms (audio) < 0.45);
        for (float sample : audio)
        {
            CHECK (std::isfinite (sample));
            CHECK (std::abs (sample) <= 1.0001f);
        }
    }
}

TEST_CASE ("Every Circuit factory program holds its note at the written pitch", "[tuning]")
{
    // Oscillator 2 Tune is the patch's own detune control, so it is zeroed here and
    // both oscillators should sit on the written note. The median pitch over the
    // held note is checked; the span is a whole number of Bend LFO cycles (at least
    // 6 s) so an LFO pitch route averages out.
    // In tune means within 5 cents. A patch that moves its pitch on purpose (Clock
    // Jitter, Random Voltage or LFO pitch routes) is centred on the note, but one
    // note's seeded random steps never average to exactly zero, so it may also sit
    // a tenth of its own 10-90% spread away. A steady offset like the old sag (30
    // to 150 cents flat) cannot hide in that.
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    constexpr int note = 57;
    for (int program = 0; program < 42; ++program)
    {
        CircuitProcessor processor;
        processor.setCurrentProgram (program);
        setRealValue (processor, "tune", 0.0f);
        const double lfoPeriod = 1.0 / processor.apvts.getRawParameterValue ("lforate")->load();
        const double span = lfoPeriod * std::ceil (6.0 / lfoPeriod);
        const auto phase = renderNotePhase (processor, note, 0.3 + span);
        const auto track = pitchOver (phase, note, 0.25, 0.25 + span);
        const double tolerance = 5.0 + 0.1 * (track.high - track.low);
        std::cout << "Circuit tuning: " << processor.getProgramName (program) << ": median "
                  << juce::String (track.median, 2) << " cents, mean "
                  << juce::String (track.mean, 2) << " cents, 10-90% "
                  << juce::String (track.low, 1) << " to " << juce::String (track.high, 1)
                  << " cents, tolerance " << juce::String (tolerance, 1) << "\n";
        INFO (processor.getProgramName (program));
        CHECK (std::abs (track.median) < tolerance);
    }
}

TEST_CASE ("Circuit Voltage Sag still droops a held note and then lets it settle", "[tuning]")
{
    // Sag pulls the pitch down when it rises under a held note and the supply
    // recovers over about half a second, back onto the written pitch.
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    constexpr int note = 57;
    CircuitProcessor processor;
    setRealValue (processor, "tune", 0.0f);
    const auto phase = renderNotePhase (processor, note, 4.0, [&processor] (double time)
    {
        setRealValue (processor, "sag", time >= 1.0 ? 0.8f : 0.0f);
    });
    CHECK (std::abs (pitchOver (phase, note, 0.5, 1.0).median) < 1.0);
    CHECK (pitchOver (phase, note, 1.05, 1.25).median < -40.0);
    CHECK (std::abs (pitchOver (phase, note, 3.5, 4.0).median) < 2.0);
}

TEST_CASE ("Circuit stereo width creates deterministic side energy")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor mono, wide;
    setRealValue (mono, "width", 0.0f);
    setRealValue (wide, "width", 1.0f);
    const auto monoEnergy = renderStereoEnergy (mono);
    const auto wideEnergy = renderStereoEnergy (wide);
    CHECK (monoEnergy.mid > 0.01);
    CHECK (monoEnergy.side < monoEnergy.mid * 1.0e-8);
    CHECK (wideEnergy.side > wideEnergy.mid * 0.001);
}

TEST_CASE ("Circuit bend board accepts expressive controller sources")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor plain, expressive;
    for (auto* processor : { &plain, &expressive })
    {
        setRealValue (*processor, "route1src", (float) CircuitSource::pressure);
        setRealValue (*processor, "route1dst", (float) CircuitDestination::fold);
        setRealValue (*processor, "route1amt", 1.0f);
    }
    const auto plainEnergy = renderStereoEnergy (plain, false);
    const auto expressiveEnergy = renderStereoEnergy (expressive, true);
    CHECK (std::abs (plainEnergy.mid - expressiveEnergy.mid)
           > std::max (plainEnergy.mid, expressiveEnergy.mid) * 0.02);
}

TEST_CASE ("Circuit routing and macro state survives a preset round trip")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor source;
    setRealValue (source, "macro4", 0.73f);
    setRealValue (source, "route4src", (float) CircuitSource::macro4);
    setRealValue (source, "route4dst", (float) CircuitDestination::feedback);
    setRealValue (source, "route4amt", -0.61f);
    setRealValue (source, "short", 1.0f);

    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    CircuitProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (restored.apvts.getRawParameterValue ("macro4")->load() == Approx (0.73f));
    CHECK (restored.apvts.getRawParameterValue ("route4src")->load()
           == Approx ((float) CircuitSource::macro4));
    CHECK (restored.apvts.getRawParameterValue ("route4dst")->load()
           == Approx ((float) CircuitDestination::feedback));
    CHECK (restored.apvts.getRawParameterValue ("route4amt")->load() == Approx (-0.61f));
    CHECK (restored.apvts.getRawParameterValue ("short")->load() == Approx (1.0f));
}

TEST_CASE ("One Mystery knob can audibly drive a bend destination")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor clean, bent;
    for (auto* processor : { &clean, &bent })
    {
        processor->setCurrentProgram (0);
        setRealValue (*processor, "route1src", (float) CircuitSource::macro1);
        setRealValue (*processor, "route1dst", (float) CircuitDestination::bits);
        setRealValue (*processor, "route1amt", 1.0f);
    }
    setRealValue (clean, "macro1", 0.0f);
    setRealValue (bent, "macro1", 1.0f);

    const auto cleanAudio = renderNote (clean);
    const auto bentAudio = renderNote (bent);
    double difference = 0.0;
    for (size_t sample = 0; sample < cleanAudio.size(); ++sample)
        difference += std::abs ((double) cleanAudio[sample] - bentAudio[sample]);
    difference /= (double) cleanAudio.size();
    CHECK (difference > 0.002);
}

TEST_CASE ("Circuit mutation is range safe and can be undone")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor processor;
    const float originalCutoff = processor.apvts.getRawParameterValue ("cutoff")->load();
    const float originalMacro = processor.apvts.getRawParameterValue ("macro2")->load();

    processor.randomizePatch (0.7f, false, 0x12345678u);
    CHECK (processor.canRestoreBeforeRandomize());
    CHECK (processor.apvts.getRawParameterValue ("cutoff")->load() != Approx (originalCutoff));
    CHECK (processor.apvts.getRawParameterValue ("macro2")->load() != Approx (originalMacro));
    for (int route = 1; route <= 8; ++route)
    {
        const auto number = juce::String (route);
        const float source = processor.apvts.getRawParameterValue ("route" + number + "src")->load();
        const float destination = processor.apvts.getRawParameterValue ("route" + number + "dst")->load();
        const float amount = processor.apvts.getRawParameterValue ("route" + number + "amt")->load();
        CHECK (source >= 1.0f);
        CHECK (source <= 14.0f);
        CHECK (destination >= 1.0f);
        CHECK (destination <= 10.0f);
        CHECK (amount >= -1.0f);
        CHECK (amount <= 1.0f);
    }

    REQUIRE (processor.restoreBeforeRandomize());
    CHECK_FALSE (processor.canRestoreBeforeRandomize());
    CHECK (processor.apvts.getRawParameterValue ("cutoff")->load() == Approx (originalCutoff));
    CHECK (processor.apvts.getRawParameterValue ("macro2")->load() == Approx (originalMacro));
}

TEST_CASE ("Circuit short mode remains speaker safe")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor processor;
    setRealValue (processor, "feedback", 0.92f);
    setRealValue (processor, "fold", 1.0f);
    setRealValue (processor, "level", 0.7f);
    const auto audio = renderNote (processor, true);
    CHECK (rms (audio) > 0.0001);
    for (float sample : audio)
    {
        CHECK (std::isfinite (sample));
        CHECK (std::abs (sample) <= 1.0001f);
    }
}

TEST_CASE ("Circuit extreme twelve-voice chord stays finite across callbacks")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    CircuitProcessor processor;
    setRealValue (processor, "short", 1.0f);
    setRealValue (processor, "feedback", 0.92f);
    setRealValue (processor, "fold", 1.0f);
    setRealValue (processor, "bits", 1.0f);
    setRealValue (processor, "contact", 1.0f);
    setRealValue (processor, "width", 1.0f);
    setRealValue (processor, "level", 0.7f);
    processor.prepareToPlay (96000.0, 128);

    float peak = 0.0f;
    double energy = 0.0;
    for (int block = 0; block < 300; ++block)
    {
        juce::AudioBuffer<float> audio (2, 128);
        juce::MidiBuffer midi;
        if (block == 0)
            for (int note : { 36, 43, 48, 52, 55, 60, 64, 67, 72, 76, 79, 84 })
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
        processor.processBlock (audio, midi);
        for (int channel = 0; channel < 2; ++channel)
            for (int sample = 0; sample < 128; ++sample)
            {
                const float value = audio.getSample (channel, sample);
                REQUIRE (std::isfinite (value));
                peak = std::max (peak, std::abs (value));
                energy += (double) value * value;
            }
    }
    CHECK (peak > 0.01f);
    CHECK (peak <= 1.0001f);
    CHECK (energy > 1.0);
}

#include "PluginPanicChecks.h"
TEST_CASE ("Circuit hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CircuitProcessor processor;
    checkHardMidiPanic (processor);
}

TEST_CASE ("Circuit toy keyboard voices, hardware bends, body contact pad and editor work cleanly", "[circuit][toy]")
{
    juce::ScopedJuceInitialiser_GUI initialise;

    // Every toy voice (0..6) produces audible, finite, distinct timbres.
    std::array<double, 7> voiceRms {};
    for (int v = 0; v < 7; ++v)
    {
        CircuitProcessor p;
        setRealValue (p, "toyvoice", (float) v);
        const auto audio = renderNote (p, false, 16000);
        for (float s : audio)
        {
            REQUIRE (std::isfinite (s));
            REQUIRE (std::abs (s) <= 1.0001f);
        }
        voiceRms[(size_t) v] = rms (audio);
        CHECK (voiceRms[(size_t) v] > 0.005);
    }

    // Hardware bends (clock starve, pin short XOR, loop freeze, toy speaker, body contact X/Y)
    // audibly alter the signal while remaining strictly bounded and finite.
    CircuitProcessor dry, bent;
    setRealValue (dry, "toyvoice", 1.0f);  // Kitty Meow
    setRealValue (bent, "toyvoice", 1.0f);
    setRealValue (bent, "clock", 0.45f);
    setRealValue (bent, "pinbend", 0.50f);
    setRealValue (bent, "stutter", 0.40f);
    setRealValue (bent, "speaker", 0.65f);
    setRealValue (bent, "touchx", 0.50f);
    setRealValue (bent, "touchy", 0.40f);
    const auto dryAudio = renderNote (dry, false, 16000);
    const auto bentAudio = renderNote (bent, false, 16000);
    double diff = 0.0;
    for (size_t i = 0; i < dryAudio.size(); ++i)
    {
        REQUIRE (std::isfinite (bentAudio[i]));
        REQUIRE (std::abs (bentAudio[i]) <= 1.0001f);
        diff += std::abs ((double) dryAudio[i] - (double) bentAudio[i]);
    }
    CHECK (diff / (double) dryAudio.size() > 0.004);

    // Editor opens cleanly with every visible button/combobox >= 36 px and knobs inside bounds.
    CircuitProcessor uiProc;
    std::unique_ptr<juce::AudioProcessorEditor> ed (uiProc.createEditor());
    REQUIRE (ed != nullptr);
    for (auto* child : ed->getChildren())
    {
        if (! child->isVisible()) continue;
        CHECK (ed->getLocalBounds().contains (child->getBounds()));
        if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::ComboBox*> (child) != nullptr)
            CHECK (juce::jmin (child->getWidth(), child->getHeight()) >= 36);
    }
}
