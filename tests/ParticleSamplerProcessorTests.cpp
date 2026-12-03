#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/particlesampler/ParticleSampler.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <utility>
#include <vector>
#include <thread>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double rate = 48000.0;
    struct Event { int sample; juce::MidiMessage message; };
    struct Result { std::vector<float> left, mono; bool finite = true; float peak = 0.0f; double energy = 0.0; };

    void setParameter (ParticleSamplerProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    Result render (ParticleSamplerProcessor& processor, int total, int blockSize,
                   const std::vector<Event>& events = {}, bool inputTone = false)
    {
        Result result;
        result.left.resize ((size_t) total);
        result.mono.resize ((size_t) total);
        for (int position = 0; position < total; position += blockSize)
        {
            const int count = std::min (blockSize, total - position);
            juce::MidiBuffer midi;
            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + count)
                    midi.addEvent (event.message, event.sample - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                    audio.setSample (channel, sample, inputTone
                        ? std::sin ((float) (position + sample) * .037f) * .32f : 0.0f);
            processor.processBlock (audio, midi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
                {
                    const float value = audio.getSample (channel, sample);
                    result.finite &= std::isfinite (value);
                    result.peak = std::max (result.peak, std::abs (value));
                    result.energy += (double) value * value;
                    if (channel == 0) result.left[(size_t) (position + sample)] = value;
                    result.mono[(size_t) (position + sample)] += value;
                }
        }
        return result;
    }

    std::vector<Event> phrase()
    {
        return {{0,juce::MidiMessage::noteOn(1,48,.72f)},
                {0,juce::MidiMessage::noteOn(1,55,.80f)},
                {0,juce::MidiMessage::noteOn(1,60,.88f)},
                {18000,juce::MidiMessage::noteOff(1,48)},
                {18000,juce::MidiMessage::noteOff(1,55)},
                {18000,juce::MidiMessage::noteOff(1,60)}};
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b)
    {
        double sum = 0.0;
        for (size_t index = 0; index < a.size(); ++index)
        {
            const double delta = (double) a[index] - b[index];
            sum += delta * delta;
        }
        return sum;
    }

    // Pitch estimate for a held note. Grains smear each partial into a lobe
    // as wide as the grain window, so this averages many 8192-point Hann
    // frames, locates the strongest partial by a parabola fitted to the top
    // 10 dB of its lobe, and divides by its harmonic number: the lowest
    // partial below it (down to 1/8) that is present with at least one other
    // harmonic of the same series. That is how a listener names the note:
    // the FM family's strongest partial is its 5th harmonic, the drive
    // family's half-rate sine is its fundamental, and a root-plus-fifth dyad
    // is named by its root, not the missing octave below it.
    constexpr int pitchOrder = 13, pitchSize = 1 << pitchOrder;
    constexpr double pitchBinHz = rate / pitchSize;

    std::vector<double> averagedPower (const std::vector<float>& signal, int start)
    {
        juce::dsp::FFT fft (pitchOrder);
        std::vector<float> frame (2 * pitchSize);
        std::vector<double> power (pitchSize / 2 + 1, 0.0);
        for (int offset = start; offset + pitchSize <= (int) signal.size(); offset += pitchSize / 2)
        {
            std::fill (frame.begin(), frame.end(), 0.0f);
            for (int index = 0; index < pitchSize; ++index)
                frame[(size_t) index] = signal[(size_t) (offset + index)] * (float) (.5 - .5
                    * std::cos (juce::MathConstants<double>::twoPi * index / pitchSize));
            fft.performFrequencyOnlyForwardTransform (frame.data(), true);
            for (size_t bin = 0; bin < power.size(); ++bin)
                power[bin] += (double) frame[bin] * frame[bin];
        }
        return power;
    }

    // dB by which a partial near `hz` stands above the median of the spectrum
    // 15-40 % to either side; -100 when no peak lies within 1.5 % of `hz`.
    double partialProminence (const std::vector<double>& power, double hz)
    {
        const int low = (int) std::floor (hz * .985 / pitchBinHz);
        const int high = (int) std::ceil (hz * 1.015 / pitchBinHz);
        if (low < 2 || (int) (hz * 1.4 / pitchBinHz) >= (int) power.size()) return -100.0;
        const int peak = (int) (std::max_element (power.begin() + low, power.begin() + high + 1)
                              - power.begin());
        if (peak == low || peak == high) return -100.0;
        std::vector<double> side;
        for (const auto& [from, to] : { std::pair { .6, .85 }, std::pair { 1.15, 1.4 } })
            for (int bin = (int) (hz * from / pitchBinHz); bin <= (int) (hz * to / pitchBinHz); ++bin)
                side.push_back (power[(size_t) bin]);
        std::nth_element (side.begin(), side.begin() + (long) side.size() / 2, side.end());
        const double level = (power[(size_t) peak - 1] + power[(size_t) peak] + power[(size_t) peak + 1]) / 3.0;
        return 10.0 * std::log10 (level / side[side.size() / 2]);
    }

    double soundingPitch (const std::vector<float>& signal, int start)
    {
        const auto power = averagedPower (signal, start);
        const auto from = power.begin() + (int) (40.0 / pitchBinHz);
        const int strongest = (int) (std::max_element (from, power.begin() + (int) (4000.0 / pitchBinHz))
                                   - power.begin());

        // Least-squares parabola through the log power of the lobe's top 10 dB.
        const double floorLog = std::log (power[(size_t) strongest]) - std::log (10.0);
        int low = strongest - 1, high = strongest + 1;
        while (low > 1 && std::log (power[(size_t) low - 1]) >= floorLog) --low;
        while (high + 2 < (int) power.size() && std::log (power[(size_t) high + 1]) >= floorLog) ++high;
        double s[5] {}, t[3] {};
        for (int bin = low; bin <= high; ++bin)
        {
            const double x = bin - strongest, y = std::log (power[(size_t) bin]);
            for (int p = 0; p < 5; ++p) s[p] += std::pow (x, p);
            for (int p = 0; p < 3; ++p) t[p] += y * std::pow (x, p);
        }
        auto det = [] (double a, double b, double c, double d, double e, double f,
                       double g, double h, double i)
        { return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g); };
        const double d = det (s[4], s[3], s[2], s[3], s[2], s[1], s[2], s[1], s[0]);
        const double a2 = det (t[2], s[3], s[2], t[1], s[2], s[1], t[0], s[1], s[0]) / d;
        const double a1 = det (s[4], t[2], s[2], s[3], t[1], s[1], s[2], t[0], s[0]) / d;
        const double partialHz = (strongest - a1 / (2.0 * a2)) * pitchBinHz;

        int harmonic = 1;
        for (int k = 2; k <= 8 && strongest * pitchBinHz / k >= 30.0; ++k)
        {
            const double candidate = strongest * pitchBinHz / k;
            double support = -100.0;
            for (int m = 2; m <= k + 1; ++m)
                if (m != k && m * candidate < 4500.0)
                    support = std::max (support, partialProminence (power, m * candidate));
            if (std::min (partialProminence (power, candidate), support) >= 7.5)
                harmonic = k;
        }
        return partialHz / harmonic;
    }
}

TEST_CASE ("Particle Sampler accepts matched mono and stereo capture layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Particle Sampler factory program includes an audible bounded source")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init Particle Field");
    CHECK (names.getProgramName (31) == "Last Small Star");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        ParticleSamplerProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 257);
        const auto result = render (processor, 36000, 257, phrase());
        INFO (program << ": " << names.getProgramName (program));
        CHECK (processor.getSample() != nullptr);
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-8);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("Every Particle Sampler factory program sounds at the written pitch")
{
    // A held C5 per program, measured over 6.5 s of its grain cloud. Pitch
    // Jitter is zeroed: it spreads grains evenly around the note, so the
    // jitter-free cloud is the centre under test. The sources are tuned
    // exactly; 6 cents is the measurement's own spread, because grain-wide
    // lobes tilted by the filter (Violet Pollen's 21 ms grains) or by the
    // noise floor (Particle Bass) move the fitted centre by up to ~4.5 cents.
    // The untuned sources this guards against were 3 to 31 semitones off.
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor names;
    constexpr int note = 72;
    const double written = juce::MidiMessage::getMidiNoteInHertz (note);
    std::cout << "Particle Sampler, held C5, cents from the written pitch:\n";
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        ParticleSamplerProcessor processor;
        processor.setCurrentProgram (program);
        setParameter (processor, "grainpitch", 0.0f);
        processor.prepareToPlay (rate, 256);
        const auto result = render (processor, (int) (8.0 * rate), 256,
                                    {{0, juce::MidiMessage::noteOn (1, note, .8f)}});
        const double cents = 1200.0 * std::log2 (
            soundingPitch (result.mono, (int) (1.5 * rate)) / written);
        std::cout << juce::String (program).paddedLeft (' ', 4) << "  "
                  << names.getProgramName (program).paddedRight (' ', 20)
                  << juce::String (cents, 1).paddedLeft (' ', 9) << '\n';
        INFO (program << ": " << names.getProgramName (program) << " is " << cents << " cents off");
        CHECK (std::abs (cents) < 6.0);
    }
}

TEST_CASE ("Procedural particle families and grain maps are distinct")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (int program, float position, float spray)
    {
        ParticleSamplerProcessor processor;
        processor.setCurrentProgram (program);
        setParameter (processor, "grainpos", position);
        setParameter (processor, "grainspray", spray);
        processor.prepareToPlay (rate, 128);
        return render (processor, 24000, 128, {{0,juce::MidiMessage::noteOn(1,60,.84f)}}).left;
    };
    CHECK (difference (make (0,.2f,.02f), make (1,.2f,.02f)) > .0001);
    CHECK (difference (make (2,.1f,.01f), make (2,.8f,.75f)) > .0001);
}

TEST_CASE ("Audio input capture becomes a playable embedded source")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor processor;
    processor.prepareToPlay (rate, 128);
    processor.beginRecording();
    render (processor, 8000, 128, {}, true);
    REQUIRE (processor.finishRecording());
    CHECK (processor.getSampleName() == "Captured Particle");
    setParameter (processor, "granular", 0.0f);
    setParameter (processor, "gain", -6.0f);
    const auto played = render (processor, 12000, 128,
        {{0,juce::MidiMessage::noteOn(1,60,.9f)}});
    CHECK (played.finite);
    CHECK (played.energy > 1.0e-6);
}

TEST_CASE ("Particle Sampler embeds its source and parameters in state")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor source;
    source.setCurrentProgram (19);
    setParameter (source, "grainpos", .731f);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    ParticleSamplerProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    REQUIRE (restored.getSample() != nullptr);
    CHECK (restored.getSample()->getNumSamples() == source.getSample()->getNumSamples());
    CHECK (restored.apvts.getRawParameterValue ("grainpos")->load() == Approx (.731f).margin (.002f));
}

TEST_CASE ("Particle Sampler renders its bespoke particle observatory offscreen")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    CHECK (editor->getWidth() >= 920);
    CHECK (editor->getHeight() >= 650);
    juce::Image image (juce::Image::RGB, editor->getWidth(), editor->getHeight(), true);
    {
        // End the Graphics before reading: on Windows the image is drawn with
        // Direct2D and reads as blank while a Graphics is still drawing into it.
        juce::Graphics graphics (image);
        editor->paintEntireComponent (graphics, true);
    }
    int brightPixels = 0;
    for (int y = 0; y < image.getHeight(); y += 8)
        for (int x = 0; x < image.getWidth(); x += 8)
            if (image.getPixelAt (x, y).getBrightness() > .08f) ++brightPixels;
    CHECK (brightPixels > 1000);
}

TEST_CASE ("Particle Sampler remains callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor small, large;
    small.setCurrentProgram (23);
    large.setCurrentProgram (23);
    small.prepareToPlay (rate, 64);
    large.prepareToPlay (rate, 511);
    const auto a = render (small, 42000, 64, phrase());
    const auto b = render (large, 42000, 511, phrase());
    float maximum = 0.0f;
    for (size_t index = 0; index < a.left.size(); ++index)
        maximum = std::max (maximum, std::abs (a.left[index] - b.left[index]));
    CHECK (maximum < 1.0e-6f);
}

TEST_CASE ("Dense particle clouds remain stable at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        ParticleSamplerProcessor processor;
        processor.setCurrentProgram (30);
        setParameter (processor, "graindensity", 80.0f);
        setParameter (processor, "grainpitch", 24.0f);
        setParameter (processor, "grainspray", 1.0f);
        setParameter (processor, "gain", 6.0f);
        processor.prepareToPlay (sampleRate, 257);
        std::vector<Event> events;
        for (int note = 36; note < 52; ++note)
        {
            events.push_back ({ 0, juce::MidiMessage::noteOn (1, note, .95f) });
            events.push_back ({ 18000, juce::MidiMessage::noteOff (1, note) });
        }
        const auto result = render (processor, 30000, 257, events);
        INFO (sampleRate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("ParticleSampler hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor processor;
    checkHardMidiPanic (processor);
}
TEST_CASE ("Rapid Particle capture restarts cannot publish a stale take", "[capture-threading]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ParticleSamplerProcessor processor;
    processor.prepareToPlay (rate, 128);
    processor.beginRecording();
    std::atomic<bool> run { true }, finite { true };
    std::thread writer ([&]
    {
        juce::AudioBuffer<float> audio (2, 128);
        juce::MidiBuffer midi;
        while (run.load())
        {
            for (int ch = 0; ch < 2; ++ch)
                juce::FloatVectorOperations::fill (audio.getWritePointer (ch), .125f, 128);
            processor.processBlock (audio, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 128; ++i)
                    if (! std::isfinite (audio.getSample (ch, i))) finite.store (false);
        }
    });
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        processor.beginRecording();
        processor.finishRecording(); // may defer until the writer has acknowledged stop
    }
    run.store (false); writer.join();
    REQUIRE (finite.load());
    processor.beginRecording();
    render (processor, 1024, 128, {}, true);
    REQUIRE (processor.finishRecording());
    REQUIRE (processor.getSample()->getNumSamples() == 1024);
    REQUIRE_FALSE (processor.hasPendingRecording());
    REQUIRE_FALSE (processor.isRecording());
}
