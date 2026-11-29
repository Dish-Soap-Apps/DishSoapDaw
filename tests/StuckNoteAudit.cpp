// Stuck-note audit for every bundled instrument and MIDI effect.
//
// Tester report: notes keep sounding in some instruments. A "stuck note" is a
// voice that never ends after the MIDI that started it has been answered by a
// note-off (or an all-notes-off / sustain release). This drives each processor
// through the event patterns that cause that in practice and checks:
//   instruments  - the output decays to (near) silence within a generous tail;
//   MIDI effects - every note-on they emit is matched by a note-off.
//
// A per-instrument idle baseline (no notes ever played) is measured first, so
// instruments with a constant noise floor are judged against their own floor.
//
// Run with --verify to fail on any required scenario; run bare for the table.

#include "instruments/bass/Bass.h"
#include "instruments/beats/Beats.h"
#include "instruments/breathengine/BreathEngine.h"
#include "instruments/cabinetofthings/CabinetOfThings.h"
#include "instruments/circuit/Circuit.h"
#include "instruments/dronemachine/DroneMachine.h"
#include "instruments/drummachine/DrumMachine.h"
#include "instruments/drumsynth/DrumSynth.h"
#include "instruments/electricgarden/ElectricGarden.h"
#include "instruments/ghostchoir/GhostChoir.h"
#include "instruments/guitar/Guitar.h"
#include "instruments/keys/Keys.h"
#include "instruments/operatorarcade/OperatorArcade.h"
#include "instruments/organ/Organ.h"
#include "instruments/particlesampler/ParticleSampler.h"
#include "instruments/sampler/Sampler.h"
#include "instruments/soapbubbles/SoapBubbles.h"
#include "instruments/subsynth/SubSynth.h"
#include "instruments/wavetable/WaveTable.h"
#include "instruments/wirechoir/WireChoir.h"
#include "midi-effects/arpeggiator/Arpeggiator.h"
#include "midi-effects/chord/Chord.h"
#include "midi-effects/humanize/Humanize.h"
#include "midi-effects/notefilter/NoteFilter.h"

#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int    blockSize  = 128;
    constexpr double tailSeconds = 15.0;     // after the last scripted event
    constexpr double windowSeconds = 0.5;    // measured at the very end of the tail

    struct TestPlayHead final : juce::AudioPlayHead
    {
        juce::int64 position = 0;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (120.0);
            info.setIsPlaying (true);
            info.setTimeInSamples (position);
            info.setTimeInSeconds ((double) position / sampleRate);
            info.setPpqPosition ((double) position / sampleRate * 2.0);
            info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
            return info;
        }
    };

    struct Event
    {
        double seconds;
        juce::MidiMessage message;
    };

    // Parameter churn: between `from` and `to` seconds every automatable
    // parameter is set to a fresh random value each block; at `restore` all
    // parameters go back to the values they had before the churn.
    struct Churn
    {
        double from = -1.0, to = -1.0, restore = -1.0;
    };

    struct Scenario
    {
        const char* name;
        bool required;            // false = informational (MIDI semantics are ambiguous)
        std::vector<Event> events;
        Churn churn {};
    };

    juce::MidiMessage on  (int note, int ch = 1, float v = 0.8f) { return juce::MidiMessage::noteOn (ch, note, v); }
    juce::MidiMessage off (int note, int ch = 1)                 { return juce::MidiMessage::noteOff (ch, note); }
    juce::MidiMessage cc  (int number, int value, int ch = 1)    { return juce::MidiMessage::controllerEvent (ch, number, value); }

    std::vector<Scenario> scenarios()
    {
        std::vector<Scenario> list;
        list.push_back ({ "plain on/off", true, { { 0.0, on (60) }, { 0.5, off (60) } } });
        list.push_back ({ "chord on/off", true, { { 0.0, on (48) }, { 0.0, on (55) }, { 0.0, on (60) },
                                                  { 0.0, on (64) }, { 0.6, off (48) }, { 0.6, off (55) },
                                                  { 0.6, off (60) }, { 0.6, off (64) } } });
        // Overlapping notes of the same pitch, as a piano roll produces them.
        list.push_back ({ "same pitch overlap", true, { { 0.0, on (60) }, { 0.2, on (60) },
                                                        { 0.4, off (60) }, { 0.6, off (60) } } });
        // Two note-ons answered by one note-off. MIDI does not define this,
        // but sequencers and controllers emit it; informational only.
        list.push_back ({ "retrigger, one off", false, { { 0.0, on (60) }, { 0.2, on (60) }, { 0.5, off (60) } } });
        list.push_back ({ "velocity-0 off", true, { { 0.0, on (60) }, { 0.5, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 0) } } });
        list.push_back ({ "zero length", true, { { 0.0, on (60) }, { 0.0, off (60) } } });
        list.push_back ({ "all notes off", true, { { 0.0, on (48) }, { 0.0, on (60) }, { 0.0, on (67) },
                                                   { 0.5, cc (123, 0) } } });
        list.push_back ({ "sustain pedal", true, { { 0.0, cc (64, 127) }, { 0.1, on (60) }, { 0.3, off (60) },
                                                   { 0.3, on (64) }, { 0.5, off (64) }, { 1.0, cc (64, 0) } } });
        {
            Scenario overflow { "40 notes (voice steal)", true, {} };
            for (int i = 0; i < 40; ++i)
                overflow.events.push_back ({ 0.01 * i, on (36 + i) });
            for (int i = 0; i < 40; ++i)
                overflow.events.push_back ({ 1.0, off (36 + i) });
            list.push_back (overflow);
        }
        {
            Scenario channels { "channels 2-16", true, {} };
            for (int ch = 2; ch <= 16; ++ch)
                channels.events.push_back ({ 0.0, on (40 + ch, ch) });
            for (int ch = 2; ch <= 16; ++ch)
                channels.events.push_back ({ 0.5, off (40 + ch, ch) });
            list.push_back (channels);
        }
        {
            // Notes released while every parameter is being changed (mono /
            // poly / glide / voice-count switches mid-note are classic causes).
            Scenario churnOff { "settings change, off mid-change", true,
                                { { 0.0, on (48) }, { 0.0, on (60) }, { 0.0, on (64) },
                                  { 0.6, off (48) }, { 0.6, off (60) }, { 0.6, off (64) } },
                                { 0.1, 1.0, 1.0 } };
            list.push_back (churnOff);
            Scenario churnOn { "settings change, off after", true,
                               { { 0.0, on (48) }, { 0.0, on (60) }, { 0.0, on (64) },
                                 { 1.2, off (48) }, { 1.2, off (60) }, { 1.2, off (64) } },
                               { 0.1, 1.0, 1.0 } };
            list.push_back (churnOn);
        }
        return list;
    }

    double lastEventTime (const Scenario& s)
    {
        double t = 0.0;
        for (const auto& e : s.events) t = std::max (t, e.seconds);
        return std::max (t, s.churn.restore);
    }

    float toDb (double linear) { return linear > 1.0e-9 ? (float) (20.0 * std::log10 (linear)) : -180.0f; }

    struct Renderer
    {
        juce::AudioProcessor& processor;
        TestPlayHead playHead;
        std::mt19937 random { 1234 };
        std::vector<float> saved;

        explicit Renderer (juce::AudioProcessor& p) : processor (p)
        {
            processor.setPlayHead (&playHead);
            processor.prepareToPlay (sampleRate, blockSize);
        }
        ~Renderer() { processor.releaseResources(); processor.setPlayHead (nullptr); }

        void saveParameters()
        {
            saved.clear();
            for (auto* p : processor.getParameters()) saved.push_back (p->getValue());
        }
        void restoreParameters()
        {
            auto params = processor.getParameters();
            for (int i = 0; i < params.size() && i < (int) saved.size(); ++i)
                params[i]->setValueNotifyingHost (saved[(size_t) i]);
        }
        void churnParameters()
        {
            std::uniform_real_distribution<float> dist (0.0f, 1.0f);
            for (auto* p : processor.getParameters())
                if (p->isAutomatable())
                    p->setValueNotifyingHost (dist (random));
        }

        // Plays the scenario; `onBlock` sees each processed block (audio and the
        // MIDI the processor left in the buffer). Returns peak over the window.
        double run (const Scenario& s, const std::function<void (const juce::AudioBuffer<float>&,
                                                                 const juce::MidiBuffer&)>& onBlock)
        {
            const double end = lastEventTime (s) + tailSeconds;
            const auto total = (juce::int64) (end * sampleRate);
            const auto windowStart = total - (juce::int64) (windowSeconds * sampleRate);
            double peak = 0.0;
            bool churned = false, restored = false;

            for (juce::int64 pos = 0; pos < total; pos += blockSize)
            {
                const int n = (int) std::min<juce::int64> (blockSize, total - pos);
                const double t0 = (double) pos / sampleRate;
                playHead.position = pos;

                if (s.churn.from >= 0.0 && t0 >= s.churn.from && t0 < s.churn.to)
                {
                    if (! churned) { saveParameters(); churned = true; }
                    churnParameters();
                }
                if (churned && ! restored && t0 >= s.churn.restore)
                {
                    restoreParameters();
                    restored = true;
                }

                juce::MidiBuffer midi;
                for (const auto& e : s.events)
                {
                    const auto at = (juce::int64) std::llround (e.seconds * sampleRate);
                    if (at >= pos && at < pos + n)
                        midi.addEvent (e.message, (int) (at - pos));
                }

                juce::AudioBuffer<float> block (std::max (2, processor.getTotalNumOutputChannels()), n);
                block.clear();
                processor.processBlock (block, midi);
                if (onBlock) onBlock (block, midi);

                if (pos + n > windowStart)
                    for (int ch = 0; ch < block.getNumChannels(); ++ch)
                        for (int i = std::max (0, (int) (windowStart - pos)); i < n; ++i)
                        {
                            const float v = block.getSample (ch, i);
                            peak = std::max (peak, std::isfinite (v) ? (double) std::abs (v) : 1.0e9);
                        }
            }
            return peak;
        }
    };

    template <typename T>
    std::function<std::unique_ptr<juce::AudioProcessor>()> factory()
    {
        return [] { return std::unique_ptr<juce::AudioProcessor> (new T()); };
    }

    struct Entry
    {
        const char* name;
        std::function<std::unique_ptr<juce::AudioProcessor>()> make;
    };
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const bool verify = argc > 1 && std::strcmp (argv[1], "--verify") == 0;
    using namespace dishsoap;

    const std::vector<Entry> instruments {
        { "bass",            factory<BassProcessor>() },
        { "beats",           factory<BeatsProcessor>() },
        { "breathengine",    factory<BreathEngineProcessor>() },
        { "cabinetofthings", factory<CabinetOfThingsProcessor>() },
        { "circuit",         factory<CircuitProcessor>() },
        { "dronemachine",    factory<DroneMachineProcessor>() },
        { "drummachine",     factory<DrumMachineProcessor>() },
        { "drumsynth",       factory<DrumSynthProcessor>() },
        { "electricgarden",  factory<ElectricGardenProcessor>() },
        { "ghostchoir",      factory<GhostChoirProcessor>() },
        { "guitar",          factory<GuitarProcessor>() },
        { "keys",            factory<KeysProcessor>() },
        { "operatorarcade",  factory<OperatorArcadeProcessor>() },
        { "organ",           factory<OrganProcessor>() },
        { "particlesampler", factory<ParticleSamplerProcessor>() },
        { "sampler",         factory<SamplerProcessor>() },
        { "soapbubbles",     factory<SoapBubblesProcessor>() },
        { "subsynth",        factory<SubSynthProcessor>() },
        { "wavetable",       factory<WaveTableProcessor>() },
        { "wirechoir",       factory<WireChoirProcessor>() },
    };
    const std::vector<Entry> midiEffects {
        { "arpeggiator", factory<ArpeggiatorProcessor>() },
        { "chord",       factory<ChordProcessor>() },
        { "humanize",    factory<HumanizeProcessor>() },
        { "notefilter",  factory<NoteFilterProcessor>() },
    };

    const auto list = scenarios();
    bool ok = true;
    int failures = 0;

    std::cout << "Instruments: peak level (dBFS) in the last " << windowSeconds << " s of a "
              << tailSeconds << " s tail. FAIL = more than 12 dB above the instrument's own idle floor"
              << " and above -90 dBFS.\n\n";
    for (const auto& entry : instruments)
    {
        double idle = 0.0;
        {
            auto p = entry.make();
            Renderer r (*p);
            idle = r.run (Scenario { "idle", false, {} }, {});
        }
        const float idleDb = toDb (idle);
        const float limitDb = std::max (-90.0f, idleDb + 12.0f);
        std::cout << entry.name << "  (idle " << std::fixed << std::setprecision (1) << idleDb << " dBFS)\n";
        for (const auto& s : list)
        {
            auto p = entry.make();
            Renderer r (*p);
            const float db = toDb (r.run (s, {}));
            const bool stuck = db > limitDb;
            if (stuck && s.required) { ok = false; ++failures; }
            std::cout << "    " << std::left << std::setw (34) << s.name << std::right << std::setw (8)
                      << db << "  " << (stuck ? (s.required ? "FAIL" : "stuck (info)") : "ok") << "\n";
        }
    }

    std::cout << "\nMIDI effects: notes emitted without a matching note-off after a "
              << tailSeconds << " s tail.\n\n";
    for (const auto& entry : midiEffects)
    {
        std::cout << entry.name << "\n";
        for (const auto& s : list)
        {
            auto p = entry.make();
            Renderer r (*p);
            std::map<std::pair<int, int>, int> held;   // (channel, note) -> outstanding ons
            r.run (s, [&held] (const juce::AudioBuffer<float>&, const juce::MidiBuffer& out)
            {
                for (const auto meta : out)
                {
                    const auto m = meta.getMessage();
                    if (m.isNoteOn())
                        ++held[{ m.getChannel(), m.getNoteNumber() }];
                    else if (m.isNoteOff())
                    {
                        auto& count = held[{ m.getChannel(), m.getNoteNumber() }];
                        count = std::max (0, count - 1);
                    }
                    else if (m.isAllNotesOff() || m.isAllSoundOff())
                        for (auto& [key, count] : held)
                            if (key.first == m.getChannel()) count = 0;
                }
            });
            int outstanding = 0;
            for (const auto& [key, count] : held) outstanding += count;
            const bool stuck = outstanding > 0;
            if (stuck && s.required) { ok = false; ++failures; }
            std::cout << "    " << std::left << std::setw (34) << s.name << std::right << std::setw (8)
                      << outstanding << "  " << (stuck ? (s.required ? "FAIL" : "stuck (info)") : "ok") << "\n";
        }
    }

    std::cout << "\n" << (ok ? "No stuck notes in required scenarios." : std::to_string (failures) + " failing scenario(s).")
              << "\n";
    return verify && ! ok ? 1 : 0;
}
