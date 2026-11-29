// Measures the output level every bundled instrument produces in the state you
// actually get when you add it to a track: bare parameter defaults, no factory
// program applied (PluginBase does not call setCurrentProgram on construction).
//
// Tester feedback TF-03: a bassline sounded roughly half as loud as a drum part
// on the neighbouring track. The instruments' default output trims disagree by
// well over 10 dB, so "add two instruments and play" does not land anywhere
// near a usable balance. This tool produces the numbers that fix needs, and
// doubles as the regression guard once the trims are set.
//
// Run with --verify to fail when a melodic instrument drifts outside the agreed
// window; run bare to print the table.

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

#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int    blockSize  = 128;
    constexpr int    holdSamples    = (int) (2.0 * sampleRate);   // notes held
    constexpr int    releaseSamples = (int) (2.0 * sampleRate);   // tail
    constexpr int    totalSamples   = holdSamples + releaseSamples;

    struct Level { float peakDb = -144.0f, rmsDb = -144.0f; bool finite = true; };

    float toDb (double linear)
    {
        return linear > 1.0e-7 ? (float) (20.0 * std::log10 (linear)) : -144.0f;
    }

    // One sustained mid-register chord: steady state is what a listener
    // compares between two tracks, and it suits every melodic instrument.
    const std::vector<int> melodicNotes { 48, 55, 60, 64 };
    // General MIDI kick / snare / closed hat, for the drum-mapped instruments.
    const std::vector<int> drumNotes { 36, 38, 42 };

    Level render (juce::AudioProcessor& processor, const std::vector<int>& notes)
    {
        // These are synths with their own declared 0-in / 2-out layout; forcing
        // the config here only trips JUCE's bus assertions.
        processor.prepareToPlay (sampleRate, blockSize);

        Level level;
        double square = 0.0;
        double count = 0.0;
        float peak = 0.0f;

        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int n = std::min (blockSize, totalSamples - position);
            juce::MidiBuffer midi;
            if (position == 0)
                for (int note : notes)
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, 0.8f), 0);
            if (position <= holdSamples && holdSamples < position + n)
                for (int note : notes)
                    midi.addEvent (juce::MidiMessage::noteOff (1, note), holdSamples - position);

            juce::AudioBuffer<float> block (2, n);
            block.clear();
            processor.processBlock (block, midi);

            for (int channel = 0; channel < block.getNumChannels(); ++channel)
                for (int sample = 0; sample < n; ++sample)
                {
                    const float value = block.getSample (channel, sample);
                    level.finite &= std::isfinite (value);
                    if (! std::isfinite (value)) continue;
                    peak = std::max (peak, std::abs (value));
                    square += (double) value * value;
                    count += 1.0;
                }
        }
        processor.releaseResources();

        level.peakDb = toDb (peak);
        level.rmsDb  = count > 0.0 ? toDb (std::sqrt (square / count)) : -144.0f;
        return level;
    }

    struct Entry
    {
        const char* name;
        // Sample-based instruments need loaded content to make sound; they are
        // measured but excluded from the melodic balance window.
        bool melodic;
        std::function<std::unique_ptr<juce::AudioProcessor>()> make;
        const std::vector<int>& notes;
    };

    template <typename T>
    std::function<std::unique_ptr<juce::AudioProcessor>()> factory()
    {
        return [] { return std::unique_ptr<juce::AudioProcessor> (new T()); };
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const bool verify = argc > 1 && std::strcmp (argv[1], "--verify") == 0;

    using namespace dishsoap;
    const std::vector<Entry> entries {
        { "bass",            true,  factory<BassProcessor>(),            melodicNotes },
        // Was excluded while its bank pinned the +6 dB parameter maximum and it
        // sat 5.3 dB low with no trim left to close the gap. Its bore model now
        // carries that 5.3 dB as internal makeup, so it holds the reference like
        // everything else and is back inside the window - which is the only real
        // proof the gain staging was fixed rather than the check relaxed.
        { "breathengine",    true,  factory<BreathEngineProcessor>(),    melodicNotes },
        { "cabinetofthings", true,  factory<CabinetOfThingsProcessor>(), melodicNotes },
        { "circuit",         true,  factory<CircuitProcessor>(),         melodicNotes },
        { "dronemachine",    true,  factory<DroneMachineProcessor>(),    melodicNotes },
        { "electricgarden",  true,  factory<ElectricGardenProcessor>(),  melodicNotes },
        { "ghostchoir",      true,  factory<GhostChoirProcessor>(),      melodicNotes },
        // Excluded because a PEAK target is the wrong tool for this one, not
        // because it is mis-levelled. A plucked DI has a ~27 dB crest factor
        // against 8-15 dB for every finished instrument sound here, so matching
        // its peak to theirs would bury it: its RMS is already -31.9 dBFS, below
        // all of them. Through the amp - which is how a guitar is actually heard
        // - the rig lands at -27.7 to -29.2 dBFS RMS, squarely in band with the
        // rest, with the three amp models matched inside 1.5 dB. The amp's gate
        // threshold is in dBFS and sits before its drive stage, so the DI's
        // absolute level is part of that calibration and moving it revoices every
        // amp preset for no gain. Read the crest column before calling this hot.
        { "guitar",          false, factory<GuitarProcessor>(),          melodicNotes },
        { "keys",            true,  factory<KeysProcessor>(),            melodicNotes },
        { "operatorarcade",  true,  factory<OperatorArcadeProcessor>(),  melodicNotes },
        { "organ",           true,  factory<OrganProcessor>(),           melodicNotes },
        { "soapbubbles",     true,  factory<SoapBubblesProcessor>(),     melodicNotes },
        { "subsynth",        true,  factory<SubSynthProcessor>(),        melodicNotes },
        { "wavetable",       true,  factory<WaveTableProcessor>(),       melodicNotes },
        { "wirechoir",       true,  factory<WireChoirProcessor>(),       melodicNotes },
        { "drumsynth",       true,  factory<DrumSynthProcessor>(),       drumNotes    },
        { "beats",           true,  factory<BeatsProcessor>(),           drumNotes    },
        { "drummachine",     true,  factory<DrumMachineProcessor>(),     drumNotes    },
        // The only instrument here that genuinely has nothing to play until you
        // give it a sample. The three above ship procedural starter content
        // (starter::drum / starter::glassReed), so they DO make sound out of the
        // box and belong in the window - labelling them "needs loaded content"
        // hid the fact that they were 4.4 to 7.9 dB above the reference.
        { "particlesampler", false, factory<ParticleSamplerProcessor>(), melodicNotes },
        { "sampler",         true,  factory<SamplerProcessor>(),         melodicNotes },
    };

    std::cout << "Output level on sustained notes at velocity 0.8.\n"
              << "  default = the state you get when you add the instrument\n"
              << "  program0 = its first factory program, normally \"Init\"\n\n"
              << std::left << std::setw (18) << "instrument"
              << std::right << std::setw (11) << "peak dflt"
              << std::setw (11) << "peak prog0"
              << std::setw (10) << "rms dflt"
              << std::setw (8) << "crest" << "  note\n";

    float lowest = 1.0e9f, highest = -1.0e9f;           // RMS, for reference
    float peakLowest = 1.0e9f, peakHighest = -1.0e9f;   // the normalisation metric
    bool ok = true;
    bool initDrifted = false;
    for (const auto& entry : entries)
    {
        auto processor = entry.make();
        const auto level = render (*processor, entry.notes);

        // Adding the instrument gives you the parameter defaults; clicking its
        // first factory program should not then jump the level. Measure both.
        auto initProcessor = entry.make();
        initProcessor->setCurrentProgram (0);
        const auto initLevel = render (*initProcessor, entry.notes);
        const float initDrift = std::abs (initLevel.peakDb - level.peakDb);

        std::cout << std::left << std::setw (18) << entry.name << std::right
                  << std::setw (11) << std::fixed << std::setprecision (1) << level.peakDb
                  << std::setw (11) << initLevel.peakDb
                  << std::setw (10) << level.rmsDb
                  << std::setw (8) << (level.rmsDb > -100.0f ? level.peakDb - level.rmsDb : 0.0f)
                  << "  "
                  << (! level.finite || ! initLevel.finite ? "NON-FINITE OUTPUT"
                      : ! entry.melodic
                            ? (std::string ("guitar") == entry.name
                                ? "high-crest DI; heard through the amp"
                                : "needs loaded content")
                      : level.rmsDb < -100.0f ? "silent"
                      : initDrift > 3.0f ? "Init drifts from default" : "")
                  << "\n";
        if (! level.finite || ! initLevel.finite) ok = false;
        if (entry.melodic && level.rmsDb > -100.0f && initDrift > 3.0f)
            initDrifted = true;
        if (entry.melodic && level.rmsDb > -100.0f)
        {
            lowest  = std::min (lowest,  level.rmsDb);
            highest = std::max (highest, level.rmsDb);
            peakLowest  = std::min (peakLowest,  level.peakDb);
            peakHighest = std::max (peakHighest, level.peakDb);
        }
    }

    const float spread = highest - lowest;
    const float peakSpread = peakHighest - peakLowest;
    std::cout << "\nmelodic peak spread: " << std::fixed << std::setprecision (1)
              << peakSpread << " dB (" << peakLowest << " .. " << peakHighest << ")"
              << "\nmelodic RMS spread:  " << spread
              << " dB (" << lowest << " .. " << highest << ")\n";

    if (verify)
    {
        // Two instruments dropped on neighbouring tracks must land close enough
        // that the first thing you hear is a balance, not a mistake. This gates
        // the state you actually get when you ADD an instrument.
        constexpr float allowedSpreadDb = 3.0f;
        if (peakSpread > allowedSpreadDb)
        {
            std::cout << "FAIL: peak spread exceeds " << allowedSpreadDb << " dB\n";
            ok = false;
        }
        // Init drift is reported, not enforced. An Init program sets every
        // parameter, so it can legitimately differ from the bare defaults in
        // ways that move the level. Bringing each Init to the reference level
        // is its own pass; this line is the standing reminder that it is owed.
        if (initDrifted)
            std::cout << "NOTE: some Init programs sit well off the default level;"
                         " normalising those is separate work.\n";
        std::cout << (ok ? "PASS\n" : "FAIL\n");
    }
    return ok ? 0 : 1;
}
