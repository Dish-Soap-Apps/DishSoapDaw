#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/breathengine/BreathEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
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

    void setParameter (BreathEngineProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    Result render (BreathEngineProcessor& processor, int total, int blockSize,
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
            {0,juce::MidiMessage::noteOn(1,55,.68f)}, {9000,juce::MidiMessage::noteOff(1,55)},
            {9600,juce::MidiMessage::noteOn(1,60,.78f)}, {19000,juce::MidiMessage::noteOff(1,60)},
            {19600,juce::MidiMessage::noteOn(1,64,.88f)}, {29200,juce::MidiMessage::noteOff(1,64)},
            {29800,juce::MidiMessage::noteOn(1,67,.82f)}, {43000,juce::MidiMessage::noteOff(1,67)}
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

    // The BreathEngineAuditionRender phrase the bank is calibrated on.
    std::vector<Event> auditionPhrase()
    {
        struct Note { int start, length, number; float velocity; };
        constexpr std::array<Note, 8> notes {{
            {0,24000,55,.64f}, {25000,23500,60,.76f}, {49500,23500,62,.82f},
            {74000,30000,64,.90f}, {105000,22500,67,.86f}, {128500,22500,65,.78f},
            {152000,25000,62,.72f}, {178000,42000,60,.88f}
        }};
        std::vector<Event> events;
        for (const auto& note : notes)
        {
            events.push_back ({ note.start, juce::MidiMessage::noteOn (1, note.number, note.velocity) });
            events.push_back ({ note.start + note.length, juce::MidiMessage::noteOff (1, note.number) });
        }
        events.push_back ({ 96000, juce::MidiMessage::controllerEvent (1, 2, 108) });
        events.push_back ({ 96000, juce::MidiMessage::channelPressureChange (1, 78) });
        return events;
    }

    // RMS in dBFS of the five-second audition phrase. program < 0 keeps the
    // defaults; modelToUse < 0 keeps the program's own model.
    float auditionLevel (int program, int modelToUse = -1)
    {
        BreathEngineProcessor processor;
        if (program >= 0) processor.setCurrentProgram (program);
        if (modelToUse >= 0) setParameter (processor, "model", (float) modelToUse);
        processor.prepareToPlay (rate, 128);
        constexpr int total = 5 * (int) rate;
        const auto result = render (processor, total, 128, auditionPhrase());
        return (float) (10.0 * std::log10 (result.energy / (2.0 * total)));
    }

    float median (std::vector<float> values)
    {
        std::sort (values.begin(), values.end());
        const size_t middle = values.size() / 2;
        return values.size() % 2 == 1 ? values[middle] : .5f * (values[middle - 1] + values[middle]);
    }

    std::vector<float> renderModel (int modelToUse, float breath = .72f)
    {
        BreathEngineProcessor processor;
        setParameter (processor, "model", (float) modelToUse);
        setParameter (processor, "breath", breath);
        setParameter (processor, "attack", .003f);
        setParameter (processor, "room", 0.0f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 24000, 128,
                       {{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    }
}

namespace
{
    // How much of a steady note is really that note. The share is the energy
    // at its harmonics (within about half a semitone) over all of it, so breath
    // noise and thumps score near zero whatever their level. The cents come
    // from the strongest point near the fundamental. A long Hann window keeps
    // neighbouring notes and DC out of both.
    struct PitchReading { double share = 0.0, fundamental = 0.0, cents = 0.0, rmsDb = -200.0; };

    double toneEnergy (const std::vector<float>& audio, int start, int length, double hz, double sampleRate)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * hz / sampleRate, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < length; ++i)
        {
            const double window = .5 - .5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / length);
            const double s = audio[(size_t) (start + i)] * window + c * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        // Scaled so a sine of amplitude a reads a*a/2, its mean square.
        return (s1 * s1 + s2 * s2 - c * s1 * s2) * 8.0 / ((double) length * length);
    }

    PitchReading readPitch (const std::vector<float>& audio, int start, int length, int note, double sampleRate)
    {
        PitchReading reading;
        double total = 1.0e-20, windowSum = 0.0;
        for (int i = 0; i < length; ++i)
        {
            const double window = .5 - .5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / length);
            total += std::pow (audio[(size_t) (start + i)] * window, 2.0);
            windowSum += window * window;
        }
        total /= windowSum;
        reading.rmsDb = 10.0 * std::log10 (total);
        const double base = juce::MidiMessage::getMidiNoteInHertz (note);
        double best = 0.0;
        for (double cents = -70.0; cents <= 70.0; cents += 2.0)
        {
            const double energy = toneEnergy (audio, start, length, base * std::pow (2.0, cents / 1200.0), sampleRate);
            if (energy > best) { best = energy; reading.cents = cents; }
        }
        reading.fundamental = best / total;
        const double tuned = base * std::pow (2.0, reading.cents / 1200.0);
        double harmonic = 0.0;
        for (int k = 1; tuned * k < sampleRate * .45 && k <= 24; ++k)
        {
            double strongest = 0.0;
            for (double offset = -3.0; offset <= 3.0; offset += 1.0)
                strongest = std::max (strongest, toneEnergy (audio, start, length, tuned * k + offset * sampleRate / length, sampleRate));
            harmonic += strongest;
        }
        reading.share = std::min (1.0, harmonic / total);
        return reading;
    }

    // Holds one note for 1.5 s and reads the last 0.6 s of it. program < 0
    // keeps the defaults, model < 0 keeps the program's own.
    PitchReading heldNote (int program, int note, int model = -1, double sampleRate = rate, float velocity = .8f,
                           const std::vector<std::pair<const char*, float>>& changes = {})
    {
        BreathEngineProcessor processor;
        if (program >= 0) processor.setCurrentProgram (program);
        if (model >= 0) setParameter (processor, "model", (float) model);
        for (const auto& [id, value] : changes) setParameter (processor, id, value);
        processor.prepareToPlay (sampleRate, 128);
        const int total = (int) (1.5 * sampleRate), length = (int) (.6 * sampleRate);
        const auto audio = render (processor, total, 128, {{ 0, juce::MidiMessage::noteOn (1, note, velocity) }});
        std::vector<float> mono (audio.left.size());
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = .5f * (audio.left[i] + audio.right[i]);
        return readPitch (mono, total - length, length, note, sampleRate);
    }
}

// Prints the pitch of every program; run it by name when changing a model.
TEST_CASE ("Breath Engine pitch report", "[.report]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    for (int program = -5; program < names.getNumPrograms(); ++program)
    {
        std::printf ("%-20s", program < 0 ? (juce::String ("defaults, model ") + juce::String (program + 5)).toRawUTF8()
                                          : names.getProgramName (program).toRawUTF8());
        for (int note : { 48, 55, 62, 69, 76 })
        {
            const auto r = program < 0 ? heldNote (-1, note, program + 5) : heldNote (program, note);
            std::printf (" | %d: %3.0f%% f0 %3.0f%% %+4.0fc %5.1fdB", note, 100.0 * r.share, 100.0 * r.fundamental, r.cents, r.rmsDb);
        }
        std::printf ("\n");
    }
}

// Prints each model's level for every program's settings, and the harmonics
// of a held D4 in dB below its fundamental (2 to 7).
TEST_CASE ("Breath Engine level and harmonic report", "[.report]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    for (int program = -1; program < names.getNumPrograms(); ++program)
    {
        std::printf ("L %2d %-20s", program, program < 0 ? "defaults" : names.getProgramName (program).toRawUTF8());
        for (int model = 0; model < 5; ++model) std::printf (" %6.2f", auditionLevel (program, model));
        std::printf ("  own %6.2f", auditionLevel (program));
        BreathEngineProcessor processor;
        if (program >= 0) processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 128);
        const auto audio = render (processor, 72000, 128, {{ 0, juce::MidiMessage::noteOn (1, 62, .8f) }});
        const double hz = juce::MidiMessage::getMidiNoteInHertz (62);
        const double first = toneEnergy (audio.left, 43200, 28800, hz, rate);
        std::printf ("  peak %5.1f  H2-7:", 20.0 * std::log10 (audio.peak + 1.0e-9));
        for (int k = 2; k <= 7; ++k)
            std::printf (" %4.0f", 10.0 * std::log10 (toneEnergy (audio.left, 43200, 28800, hz * k, rate) / first + 1.0e-12));
        std::printf ("\n");
    }
}

// Prints a fingerprint of every program's audition render, to prove that a
// change to one model leaves the others bit for bit as they were.
TEST_CASE ("Breath Engine fingerprints", "[.report]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        BreathEngineProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 128);
        const auto result = render (processor, 5 * (int) rate, 128, auditionPhrase());
        juce::uint64 hash = 1469598103934665603ull;
        for (const auto* side : { &result.left, &result.right })
            for (const float value : *side)
            {
                juce::uint32 bits = 0;
                std::memcpy (&bits, &value, sizeof (bits));
                hash = (hash ^ bits) * 1099511628211ull;
            }
        std::printf ("%2d %-20s %016llx\n", program, names.getProgramName (program).toRawUTF8(), (unsigned long long) hash);
    }
}

TEST_CASE ("Every Breath Engine program plays the written note", "[pitch]")
{
    // The flute, clarinet and sax programs used to be breath noise and a thump:
    // 0 to 1% of their sound was at the written pitch, and tests that asked
    // only for some sound passed.
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
        for (int note : { 43, 55, 67, 79 })
        {
            const auto r = heldNote (program, note);
            INFO (names.getProgramName (program) << ", note " << note << ": " << 100.0 * r.share << "% harmonic, "
                  << 100.0 * r.fundamental << "% fundamental, " << r.cents << " cents");
            CHECK (r.share > .85);
            CHECK (r.fundamental > .60);
            CHECK (std::abs (r.cents) <= 4.0);
        }
}

TEST_CASE ("Flute clarinet and sax hold their pitch across sample rates range and extreme settings", "[pitch]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (int model = 0; model < 3; ++model)
    {
        for (double sampleRate : { 44100.0, 48000.0, 96000.0 })
            for (int note : { 36, 60, 84, 96 })
            {
                const auto r = heldNote (-1, note, model, sampleRate);
                INFO ("model " << model << " at " << sampleRate << " Hz, note " << note << ": "
                      << 100.0 * r.share << "% harmonic, " << 100.0 * r.fundamental << "% fundamental, " << r.cents << " cents");
                CHECK (r.share > .90);
                CHECK (r.fundamental > .60);
                CHECK (std::abs (r.cents) <= 4.0);
            }

        // Each control at both ends on its own, then all together. Growl and
        // vibrato are meant to move the note and have their own test above.
        std::vector<std::vector<std::pair<const char*, float>>> settings;
        for (const char* id : { "breath", "embouchure", "reed", "bore", "bell", "turbulence", "overblow", "body", "room" })
            for (float value : { id == std::string ("breath") ? .15f : 0.0f, 1.0f })
                settings.push_back ({ { id, value } });
        settings.push_back ({ { "brightness", 500.0f } });
        settings.push_back ({ { "brightness", 18000.0f } });
        for (float value : { 0.0f, 1.0f })
            settings.push_back ({ { "embouchure", value }, { "reed", value }, { "bore", value }, { "bell", value } });
        for (const auto& changes : settings)
            for (int note : { 48, 72 })
            {
                const auto r = heldNote (-1, note, model, rate, .8f, changes);
                INFO ("model " << model << ", " << changes.front().first << " = " << changes.front().second
                      << (changes.size() > 1 ? " and the rest" : "") << ", note " << note << ": "
                      << 100.0 * r.share << "% harmonic, " << 100.0 * r.fundamental << "% fundamental, "
                      << r.cents << " cents, " << r.rmsDb << " dB");
                CHECK (r.share > .75);
                CHECK (r.fundamental > .40);
                CHECK (std::abs (r.cents) <= 4.0);
                CHECK (r.rmsDb > -60.0);
            }

        // Soft and hard playing both speak.
        for (float velocity : { .1f, 1.0f })
            CHECK (heldNote (-1, 62, model, rate, velocity).share > .85);
    }
}

TEST_CASE ("Flute clarinet and sax keep their own harmonics", "[pitch]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    // Harmonics 2 to 5 of a held D4 in dB against its fundamental, averaged
    // over the model's six programs.
    auto harmonics = [] (int model)
    {
        std::array<double, 6> level {};
        for (int program = model * 6; program < model * 6 + 6; ++program)
        {
            BreathEngineProcessor processor;
            processor.setCurrentProgram (program);
            processor.prepareToPlay (rate, 128);
            const auto audio = render (processor, 72000, 128, {{ 0, juce::MidiMessage::noteOn (1, 62, .8f) }});
            const double hz = juce::MidiMessage::getMidiNoteInHertz (62);
            const double first = toneEnergy (audio.left, 43200, 28800, hz, rate);
            for (size_t k = 2; k <= 5; ++k)
                level[k] += 10.0 * std::log10 (toneEnergy (audio.left, 43200, 28800, hz * (double) k, rate) / first + 1.0e-12) / 6.0;
        }
        return level;
    };
    const auto flute = harmonics (0), clarinet = harmonics (1), sax = harmonics (2);
    CHECK (flute[2] < -12.0);              // close to a sine ...
    CHECK (flute[2] > flute[3]);           // ... with the octave above it first
    CHECK (clarinet[3] > clarinet[2] + 20.0);   // odd harmonics only
    CHECK (clarinet[5] > clarinet[4] + 20.0);
    CHECK (sax[2] > -16.0);                // a full series, stronger than the flute's
    CHECK (sax[4] > -26.0);
    CHECK (sax[4] > flute[4] + 8.0);

    // Blowing harder brightens the sax, not only its level.
    auto brightness = [] (float breath)
    {
        const auto r = heldNote (-1, 62, 2, rate, .8f, { { "breath", breath } });
        return 1.0 - r.fundamental / r.share;
    };
    CHECK (brightness (1.0f) > brightness (.25f) * 1.2);
}

TEST_CASE ("Embouchure shapes every model and reed tension every model but the flute", "[pitch]")
{
    // What the editor shows as active for each model (updateControlStates).
    juce::ScopedJuceInitialiser_GUI initialise;
    auto changes = [] (int model, const char* id)
    {
        auto play = [=] (float value)
        {
            BreathEngineProcessor processor;
            setParameter (processor, "model", (float) model);
            setParameter (processor, id, value);
            processor.prepareToPlay (rate, 128);
            return render (processor, 24000, 128, {{ 0, juce::MidiMessage::noteOn (1, 62, .8f) }}).left;
        };
        return difference (play (.1f), play (.9f)) > 1.0e-4;
    };
    for (int model = 0; model < 5; ++model)
    {
        INFO ("model " << model);
        CHECK (changes (model, "embouchure"));
        CHECK (changes (model, "reed") == (model != 0));
    }
}

TEST_CASE ("A Breath Engine sax line changes pitch with every note in each voice mode", "[pitch]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (int mode = 0; mode < 3; ++mode)
    {
        BreathEngineProcessor processor;
        processor.setCurrentProgram (12);   // Velvet Alto
        setParameter (processor, "voiceMode", (float) mode);
        setParameter (processor, "release", .05f);
        setParameter (processor, "room", 0.0f);
        processor.prepareToPlay (rate, 128);
        // Each note overlaps the last a little, as a played legato line does.
        constexpr std::array<int, 4> line {{ 66, 69, 71, 74 }};
        constexpr int step = 36000, overlap = 960;
        std::vector<Event> events;
        for (int i = 0; i < (int) line.size(); ++i)
        {
            events.push_back ({ i * step, juce::MidiMessage::noteOn (1, line[(size_t) i], .8f) });
            events.push_back ({ (i + 1) * step + overlap, juce::MidiMessage::noteOff (1, line[(size_t) i]) });
        }
        std::sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.sample < b.sample; });
        const auto audio = render (processor, (int) line.size() * step, 128, events);
        for (int i = 0; i < (int) line.size(); ++i)
        {
            const auto r = readPitch (audio.left, i * step + 16000, 18000, line[(size_t) i], rate);
            INFO ("mode " << mode << ", note " << line[(size_t) i] << ": " << 100.0 * r.share << "% harmonic, " << r.cents << " cents");
            CHECK (r.share > .85);
            CHECK (std::abs (r.cents) <= 6.0);
        }
    }
}

TEST_CASE ("Breath Engine accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo;
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
}

TEST_CASE ("Every Breath Engine factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    REQUIRE (names.getNumPrograms() == 32);
    CHECK (names.getProgramName (0) == "Init Breath Engine");
    CHECK (names.getProgramName (31) == "Last Exhale");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        BreathEngineProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (rate, 257);
        const auto result = render (processor, 52000, 257, phrase());
        INFO (program << ": " << names.getProgramName (program));
        CHECK (result.finite);
        CHECK (result.energy > 1.0e-7);
        CHECK (result.peak <= 1.0001f);
    }
}

TEST_CASE ("Flute reed sax brass and hybrid exciters remain distinct")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    std::array<std::vector<float>, 5> models;
    for (int model = 0; model < 5; ++model) models[(size_t) model] = renderModel (model);
    for (int first = 0; first < 5; ++first)
        for (int second = first + 1; second < 5; ++second)
        {
            INFO (first << " vs " << second);
            CHECK (difference (models[(size_t) first], models[(size_t) second]) > .0001);
        }
}

TEST_CASE ("Breath pressure and acoustic geometry alter the source model")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CHECK (difference (renderModel (2, .22f), renderModel (2, .94f)) > .0001);
    auto make = [] (float reed, float bore, float bell)
    {
        BreathEngineProcessor processor;
        setParameter (processor, "model", 1.0f);
        setParameter (processor, "reed", reed);
        setParameter (processor, "bore", bore);
        setParameter (processor, "bell", bell);
        setParameter (processor, "attack", .003f);
        processor.prepareToPlay (rate, 128);
        return render (processor, 22000, 128,
                       {{0,juce::MidiMessage::noteOn(1,57,.84f)}}).left;
    };
    CHECK (difference (make (.12f,.25f,.18f), make (.88f,.82f,.91f)) > .0001);
}

TEST_CASE ("Poly mono and legato modes enforce distinct voice behavior")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto activeAfterChord = [] (int mode)
    {
        BreathEngineProcessor processor;
        setParameter (processor, "voiceMode", (float) mode);
        processor.prepareToPlay (rate, 128);
        render (processor, 6000, 128, {
            {0,juce::MidiMessage::noteOn(1,60,.8f)}, {1200,juce::MidiMessage::noteOn(1,64,.8f)},
            {2400,juce::MidiMessage::noteOn(1,67,.8f)}});
        return processor.uiActiveVoices.load();
    };
    CHECK (activeAfterChord (0) == 3);
    CHECK (activeAfterChord (2) == 1);
    CHECK (activeAfterChord (1) >= 1);
}

TEST_CASE ("Sustain holds a bore and panic releases it")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor processor;
    setParameter (processor, "release", .02f);
    processor.prepareToPlay (rate, 128);
    render (processor, 9000, 128, {
        {0,juce::MidiMessage::noteOn(1,57,.8f)},
        {1800,juce::MidiMessage::controllerEvent(1,64,127)},
        {3600,juce::MidiMessage::noteOff(1,57)}});
    CHECK (processor.uiActiveVoices.load() == 1);
    render (processor, 12000, 128, {{0,juce::MidiMessage::allSoundOff(1)}});
    CHECK (processor.uiActiveVoices.load() == 0);
}

TEST_CASE ("Breath controller pitch pressure timbre and mod wheel are expressive")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (bool expressionEvents)
    {
        BreathEngineProcessor processor;
        processor.prepareToPlay (rate, 128);
        std::vector<Event> events {{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if (expressionEvents)
        {
            events.push_back ({2500,juce::MidiMessage::pitchWheel(1,12288)});
            events.push_back ({2500,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,2,118)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,74,105)});
            events.push_back ({2500,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render (processor, 22000, 128, events).left;
    };
    CHECK (difference (make (false), make (true)) > .0001);
}

TEST_CASE ("Breath Engine is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor small, large;
    small.setCurrentProgram (30);
    large.setCurrentProgram (30);
    small.prepareToPlay (rate, 64);
    large.prepareToPlay (rate, 511);
    const auto a = render (small, 68000, 64, phrase());
    const auto b = render (large, 68000, 511, phrase());
    float maximum = 0.0f;
    for (size_t index = 0; index < a.left.size(); ++index)
        maximum = std::max (maximum, std::abs (a.left[index] - b.left[index]));
    CHECK (maximum < 1.0e-6f);
}

TEST_CASE ("Breath Engine recalls every acoustic and performance control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::vector<std::pair<juce::String,float>> values {
        {"model",4},{"voiceMode",2},{"breath",.81f},{"embouchure",.73f},{"reed",.62f},
        {"bore",.54f},{"bell",.68f},{"turbulence",.31f},{"attack",.47f},{"release",3.2f},
        {"overblow",.72f},{"growl",.58f},{"vibratoRate",6.4f},{"vibratoDepth",.42f},
        {"keyNoise",.33f},{"brightness",9182},{"body",.64f},{"room",.47f},{"width",.88f},
        {"output",-7.3f},{"pitchRange",3}
    };
    BreathEngineProcessor source;
    for (const auto& value : values) setParameter (source, value.first, value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation (stateBlock);
    BreathEngineProcessor restored;
    restored.setStateInformation (stateBlock.getData(), (int) stateBlock.getSize());
    for (const auto& value : values)
        CHECK (restored.getState().getRawParameterValue (value.first)->load()
               == Approx (value.second).margin (.011f));
}

TEST_CASE ("Dense extreme breath performances remain stable at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (double sampleRate : {44100.0,48000.0,96000.0})
    {
        BreathEngineProcessor processor;
        for (auto id : {"breath","embouchure","reed","bore","bell","turbulence","overblow",
                        "growl","vibratoDepth","keyNoise","body","room","width"})
            setParameter (processor, id, 1.0f);
        setParameter (processor, "output", 6.0f);
        processor.prepareToPlay (sampleRate, 257);
        std::vector<Event> events;
        for (int note = 24; note < 108; ++note)
        {
            events.push_back ({(note-24)*6,juce::MidiMessage::noteOn(1,note,1.0f)});
            events.push_back ({(int)(sampleRate*.48)+(note-24)*4,juce::MidiMessage::noteOff(1,note)});
        }
        const auto result = render (processor, (int) sampleRate, 257, events);
        INFO (sampleRate);
        CHECK (result.finite);
        CHECK (result.peak <= 1.0001f);
        CHECK (result.energy > 1.0e-7);
    }
}

TEST_CASE ("Changing Instrument Model by hand keeps the loudness")
{
    // Brass used to play about 24 dB and Hybrid about 11 dB above the flute
    // and sax for the same settings, so brass programs needed Output near
    // -23 dB and a hand switch from any other model jumped by 20 dB or more.
    juce::ScopedJuceInitialiser_GUI initialise;
    {
        std::array<float, 5> atDefaults {};
        for (int model = 0; model < 5; ++model) atDefaults[(size_t) model] = auditionLevel (-1, model);
        const auto [quietest, loudest] = std::minmax_element (atDefaults.begin(), atDefaults.end());
        INFO ("defaults: flute " << atDefaults[0] << ", clarinet " << atDefaults[1] << ", sax "
              << atDefaults[2] << ", brass " << atDefaults[3] << ", hybrid " << atDefaults[4] << " dBFS RMS");
        CHECK (*loudest - *quietest <= 3.0f);
    }

    // Each model's level against the flute still depends on the settings, so
    // across the whole bank it is the typical offset that has to vanish.
    BreathEngineProcessor names;
    std::vector<float> brass, hybrid;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        const float flute = auditionLevel (program, 0);
        const float sax = auditionLevel (program, 2) - flute;
        INFO (names.getProgramName (program) << ": sax " << sax << " dB from flute");
        CHECK (std::abs (sax) <= 1.5f);
        brass.push_back (auditionLevel (program, 3) - flute);
        hybrid.push_back (auditionLevel (program, 4) - flute);
    }
    INFO ("median offset from flute: brass " << median (brass) << " dB, hybrid " << median (hybrid) << " dB");
    CHECK (std::abs (median (brass)) <= 1.0f);
    CHECK (std::abs (median (hybrid)) <= 1.0f);
}

TEST_CASE ("Every Breath Engine program keeps its calibrated loudness")
{
    // Measured before each model's fixed level moved into the DSP. Programs
    // took the inverse into their Output, so none may move.
    static constexpr std::array<float, 32> before {{
        -26.54f, -26.53f, -26.50f, -26.54f, -26.48f, -26.51f, -26.51f, -26.50f,
        -26.45f, -26.52f, -26.55f, -26.47f, -26.47f, -26.48f, -26.47f, -26.54f,
        -26.46f, -26.77f, -26.47f, -26.51f, -26.49f, -26.49f, -26.54f, -26.52f,
        -26.54f, -26.48f, -26.53f, -26.53f, -26.55f, -26.49f, -26.46f, -26.47f
    }};
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor names;
    REQUIRE (names.getNumPrograms() == (int) before.size());
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        INFO (names.getProgramName (program));
        CHECK (auditionLevel (program) == Approx (before[(size_t) program]).margin (.5f));
    }
}

TEST_CASE ("A Breath Engine project saved before the model levels keeps its loudness")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    // The state an older build saved: same parameters, Output carrying the
    // model's surplus, and no marker.
    auto oldState = [] (int program, float output, float model = -1.0f)
    {
        BreathEngineProcessor source;
        source.setCurrentProgram (program);
        juce::MemoryBlock block;
        source.getStateInformation (block);
        auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
        REQUIRE (xml != nullptr);
        xml->removeAttribute ("breathModelLevels");
        xml->getChildByAttribute ("id", "output")->setAttribute ("value", output);
        if (model >= 0.0f) xml->getChildByAttribute ("id", "model")->setAttribute ("value", model);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*xml, old);
        return old;
    };
    auto restoredOutput = [] (const juce::MemoryBlock& state)
    {
        BreathEngineProcessor processor;
        processor.setStateInformation (state.getData(), (int) state.getSize());
        return processor.getState().getRawParameterValue ("output")->load();
    };

    // "Soft Flugel" as saved by the old bank (-23.8 dB) restores to the new
    // program value and sounds the same as the program does now.
    const auto flugel = oldState (18, -23.8f);
    CHECK (restoredOutput (flugel) == Approx (0.4f).margin (.01f));
    BreathEngineProcessor restored;
    restored.setStateInformation (flugel.getData(), (int) flugel.getSize());
    restored.prepareToPlay (rate, 128);
    const auto restoredRender = render (restored, 5 * (int) rate, 128, auditionPhrase());
    CHECK ((float) (10.0 * std::log10 (restoredRender.energy / (2.0 * 5 * rate)))
           == Approx (auditionLevel (18)).margin (.05f));

    // Hybrid moves by its own level; flute, clarinet and sax do not move.
    CHECK (restoredOutput (oldState (24, -10.8f)) == Approx (0.0f).margin (.01f));
    CHECK (restoredOutput (oldState (0, -0.7f)) == Approx (-0.7f).margin (.01f));
    CHECK (restoredOutput (oldState (10, -22.2f)) == Approx (-22.2f).margin (.01f));
    CHECK (restoredOutput (oldState (17, 6.0f)) == Approx (6.0f).margin (.01f));
    // A brass project left far above the reference can only reach +6 dB.
    CHECK (restoredOutput (oldState (0, -5.5f, 3.0f)) == Approx (6.0f).margin (.01f));

    // A state saved by this build restores as saved.
    BreathEngineProcessor current;
    current.setCurrentProgram (18);
    juce::MemoryBlock saved;
    current.getStateInformation (saved);
    CHECK (restoredOutput (saved) == Approx (0.4f).margin (.01f));
}

#include "PluginPanicChecks.h"
TEST_CASE ("BreathEngine hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BreathEngineProcessor processor;
    checkHardMidiPanic (processor);
}
