#pragma once

#include <juce_core/juce_core.h>
#include <vector>

// Static guide to Dish Soap's bundled plug-ins for automation clients: what each
// one is for, which MIDI notes play which sound (drum and pad instruments only),
// and which parameter sets its overall output level, so a client can choose and
// play a plug-in without reading its source.
//
// Entries are keyed by the exact bundled product name (the "<Product Name>" in
// src/plugins/CMakeLists.txt) and listed in that file's order. noteMap gives the
// notes as the code assigns them; for the pad machines these are the default pad
// notes, which the user can remap. outputParameter is the parameter's display
// name; outputUnit is "dB" or "linear" (0..1 gain).
//
// Update this table whenever a bundled plug-in is added, renamed or removed, or
// changes its note mapping or its output-level parameter.
namespace dishsoap::agent
{
    struct BundledPluginGuide
    {
        const char* product;
        const char* summary;
        const char* noteMap;          // "36=Kick;38=Snare" or nullptr
        const char* outputParameter;  // exact parameter name, or nullptr
        const char* outputUnit;       // "dB", "linear" or nullptr
        // Other parameters the summary tells a client to set ("Play;Base Note"),
        // so get_plugin_info can say when the loaded copy lacks one (an older
        // build of the plug-in than the guide describes).
        const char* summaryParameters = nullptr;
        // Concise sound-design / pairing guidance shown directly in list_installed_plugins
        // and add_plugin so agents pick rich instruments, load presets, and pair FX properly.
        const char* tip = nullptr;
    };

    // The parameter names this guide entry relies on: its output parameter and
    // any its summary names.
    inline juce::StringArray guideParameterNames (const BundledPluginGuide& guide)
    {
        juce::StringArray names;
        if (guide.outputParameter != nullptr)
            names.add (guide.outputParameter);
        if (guide.summaryParameters != nullptr)
            names.addTokens (guide.summaryParameters, ";", {});
        names.trim();
        names.removeEmptyStrings();
        return names;
    }

    // Every bundled plug-in, in src/plugins/CMakeLists.txt order.
    inline const std::vector<BundledPluginGuide>& bundledPluginGuides()
    {
        static const std::vector<BundledPluginGuide> guides {
            // Effects
            { "Dish Soap Distortion",
              "Oversampled distortion with Soft, Hard, Fold and Sine shapers, bias, tone and mix; good for warmth, crunch or fuzz.",
              nullptr, "Level", "dB" },
            { "Dish Soap BitCrush",
              "Lo-fi bit-depth and sample-rate crusher with resonant lowpass and noise; good for retro or gritty digital textures.",
              nullptr, "Level", "dB" },
            { "Dish Soap Delay",
              "Simple stereo echo with feedback, tone, up to 4 taps and spread; good for basic echoes on any track.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Compressor",
              "Compressor with threshold, ratio, knee, makeup, detector high-pass, lookahead, parallel Mix, Peak/RMS detector, Auto Release, and Clean VCA/Opto/FET/Bus Glue character modes; optional sidechain input for ducking.",
              nullptr, "Makeup", "dB", nullptr,
              "Use Parallel Drums, Opto Vocal, FET Snare Smash or SSL Bus Glue presets; lower Mix for phase-locked parallel compression." },
            { "Dish Soap Duck",
              "Volume ducker: tempo-synced pumping (Auto, the default), a 16-step Pattern, or External mode keyed by a sidechain input.",
              nullptr, "Output", "dB" },
            { "Dish Soap Limiter",
              "Lookahead true-peak limiter with pre-limiter ADAA Soft Clip, program-dependent Auto Release and True Peak toggle; Gain drives the signal into Ceiling.",
              nullptr, "Ceiling", "dB", nullptr,
              "Use Mastering Auto or Loud Clip + Limit on the master bus; keep Ceiling at -1.0 dB for streaming." },
            { "Dish Soap Gate",
              "Noise gate / downward expander with hold, hysteresis, lookahead and detector high-pass; optional sidechain key input.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Chorus",
              "Multi-voice analog-style chorus with Chorus, Flanger and Vibrato modes, width and tone; good for widening synths.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Tremolo",
              "Tremolo or auto-pan with tempo sync, four LFO shapes and stereo phase offset; good for rhythmic volume or pan motion.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Ring Mod",
              "Ring modulator and up/down frequency shifter with a carrier LFO; good for metallic, clangorous or robotic tones.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Phaser",
              "All-pass phaser with 2 to 12 stages, centre frequency, feedback and stereo spread; good for sweeping movement.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Imager",
              "Three-band stereo width control plus studio utility controls (mono fold, stereo Balance, Invert L/R polarity, Swap L/R, and output gain); good for mono-ing bass, widening highs and fixing phase.",
              nullptr, "Gain", "dB" },
            { "Dish Soap Transient",
              "Transient shaper that boosts or softens attack and sustain separately; good for adding or removing drum punch.",
              nullptr, "Output", "dB" },
            { "Dish Soap De-esser",
              "De-esser that ducks a tunable sibilance band (Split or Wide mode, Listen solos the band); good for harsh vocals.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Ping-Pong",
              "Stereo ping-pong delay with tempo sync, feedback tone and low cut, width and ducking; good for bouncing echoes.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Tape Delay",
              "Tape echo with wow, flutter, drive, hiss, tempo sync and up to 3 heads; good for warm dub and vintage echoes.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Reverb",
              "Algorithmic reverb with pre-delay, size, decay, damping, low cut, modulation and freeze; good for rooms and halls.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Convolution",
              "Convolution reverb; starts with a synthesized room response and can load impulse response files; good for real spaces.",
              nullptr, "Level", "dB" },
            { "Dish Soap Multiband",
              "Three-band compressor with adjustable crossovers and per-band threshold, ratio, gain and solo; good for bus control.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Amp",
              "Guitar rig: 4-slot pedalboard, multi-topology 12AX7 four-channel preamp (Clean/Vintage/Modern/Fuzz with bright cap, dynamic grid-bias shift, inter-stage tightening and 4th tight metal stage), tone stack, sagging push-pull power amp, 512-tap modeled cabinets (1x12/2x12/4x12 + User IR) and FDN reverb.",
              nullptr, "Level", "dB", nullptr,
              "Try Boutique: Twin Glass, Boutique: Plexi Roar, Boutique: 5150 Tight Metal or Boutique: Djent Razor; use Rig: Bent Toy Fuzz after Dish Soap Circuit for circuit-bent pedal tones." },
            { "Dish Soap EQ",
              "Five-band parametric EQ with high/low-pass, mid/side and dynamic bands (optional sidechain); good for tone shaping.",
              nullptr, "Output Trim", "dB" },
            { "Dish Soap Spectrogram",
              "Analyser only: draws a scrolling spectrogram and passes audio through unchanged; it has no parameters.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Glitch",
              "Tempo-synced glitch: a step grid with a lane per effect (stutter, reverse, scatter, tape stop, gate, repitch, crush, filter sweep, freeze, shuffle, chaos); effects stack on a step and each has its own controls; good for edits and fills.",
              nullptr, "Output", "dB" },
            { "Dish Soap Granulator",
              "Real-time granular effect that sprays grains from a memory of recent input, with freeze, pitch and reverse; for textures.",
              nullptr, "Output", "dB" },
            { "Dish Soap Tape Machine",
              "Tape machine emulation: ADAA anti-aliased tape saturation, head bump, compression, wow, flutter, hiss and dropouts; good for analog warmth and bus glue.",
              nullptr, "Output", "dB" },
            { "Dish Soap Filter Lab",
              "Morphing resonant filter with envelope follower (input or sidechain), LFO, 8-step sequencer and comb; for filter motion.",
              nullptr, "Output", "dB" },
            { "Dish Soap Resonator",
              "Tuned modal resonator (string, tube, plate, bell) excited by the input; rings at Root Note and Idle Harmony, or MIDI notes.",
              nullptr, "Output", "dB" },
            { "Dish Soap Spectral Melt",
              "FFT spectral effect: blur, freeze, bin shift, formant shift and cross synthesis with a sidechain; good for ambient smears.",
              nullptr, "Output", "dB" },
            { "Dish Soap Flanger",
              "Flanger with Vintage BBD, Tape, Jet and Through Zero models, feedback tone and stereo phase; good for jet sweeps.",
              nullptr, "Output", "dB" },
            { "Dish Soap Rotary",
              "Rotary speaker (horn and drum) with Brake, Chorale and Tremolo speeds, mic placement and drive; good for organs and keys.",
              nullptr, "Output", "dB" },
            { "Dish Soap Spring Tank",
              "Spring reverb with tank models, drip, tension and a Kick Tank trigger that crashes the springs; good for surf and dub.",
              nullptr, "Output", "dB" },
            { "Dish Soap Looper",
              "Tempo-synced 1 to 8 bar audio looper with overdub, undo, reverse and half speed, driven by its Record/Play trigger params.",
              nullptr, "Output", "dB" },
            { "Dish Soap Radio",
              "Radio and comms emulator (AM, FM, CB, walkie-talkie, shortwave, intercom) with noise, static and squelch; for lo-fi voices.",
              nullptr, "Output", "dB" },
            { "Dish Soap Vocoder",
              "Vocoder; input is the modulator. Carrier is an internal synth played by MIDI (drones at Drone Note if none held) or sidechain.",
              nullptr, "Output", "dB" },
            { "Dish Soap Harmonizer",
              "Pitch-shifting harmonizer adding up to 4 voices at semitone intervals with level, pan, formant and delay; for vocal harmony.",
              nullptr, "Output", "dB" },

            // MIDI effects (MIDI in, MIDI out; place before an instrument)
            { "Dish Soap Arp",
              "MIDI arpeggiator: turns held notes into tempo-synced patterns with octaves, swing, euclid, ratchet, steps and hold.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Chord",
              "MIDI effect that turns each note into a chord (major, minor, 7ths, power, sus) with inversion, spread and strum.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Note Filter",
              "MIDI effect that filters notes by range, velocity and channel, transposes, and blocks or snaps notes outside a scale.",
              nullptr, nullptr, nullptr },
            { "Dish Soap Humanize",
              "MIDI effect that reshapes velocity with curves and adds random velocity and timing delay for a more human feel.",
              nullptr, nullptr, nullptr, nullptr,
              "Insert before an instrument on MIDI tracks so quantized patterns breathe like a real performer." },

            // Instruments
            { "Dish Soap SubSynth",
              "Polyphonic two-oscillator subtractive synth with sub, noise, pre-filter drive, analog drift, stereo chorus/spread, resonant lowpass, glide and LFOs; good for bass, leads, pads and polysynths.",
              nullptr, "Level", "linear", nullptr,
              "Always load a factory program with set_plugin_program (Init is a quiet raw saw); send to a Reverb/Delay return for space." },
            { "Dish Soap Sampler",
              "Multi-zone sampler with filter, LFOs, looping and granular mode; starts with a synthesized starter tone until samples load.",
              nullptr, "Gain", "dB", nullptr,
              "Starts on a basic synthetic starter tone (agents cannot load .wav files); prefer dedicated instruments unless the user already loaded samples." },
            { "Dish Soap DrumMachine",
              "16-pad sample drum machine with choke groups and reverb/delay sends; ships a synthesized starter kit; pads are remappable.",
              "36=Kick;37=Rim;38=Snare;39=Clap;42=ClosedHat;44=PedalHat;45=LowTom;46=OpenHat;47=MidTom;48=HiTom;"
              "49=Crash;50=HiTom2;51=Ride;53=Bell;54=Tamb;55=Splash",
              "Level", "dB", nullptr,
              "Ships synthesized starter drums; prefer Dish Soap DrumSynth for electronic beats unless the user loaded custom drum samples." },
            { "Dish Soap Beats",
              "16-pad groovebox with a step sequencer and factory grooves (runs with host transport, empty by default); MIDI plays pads.",
              "36=Kick;37=Rim;38=Snare;39=Clap;42=ClosedHat;44=PedalHat;45=LowTom;46=OpenHat;47=MidTom;48=HiTom;"
              "49=Crash;50=HiTom2;51=Ride;53=Bell;54=Tamb;55=Splash",
              "Level", "dB", nullptr,
              "Empty pattern by default; load a factory groove program or use Dish Soap DrumSynth for custom MIDI drum patterns." },
            { "Dish Soap DrumSynth",
              "Synthesized 808/909-style drum kit (kick, snare, hats, toms, clap, rim) on the GM note map; no samples; for electronic beats.",
              "33=Rim click;35=Kick;36=Kick;37=Rim click;38=Snare;39=Clap;40=Snare;41=Low tom;42=Closed hat;43=Low tom;"
              "44=Pedal hat;45=Mid tom;46=Open hat;47=Mid tom;48=High tom;49=Cymbal;50=High tom;51=Cymbal;55=Cymbal;"
              "57=Cymbal;59=Cymbal",
              "Level", "dB", nullptr,
              "Load a genre preset (Boom Bap, Trap Tight, Warehouse, Nine Knock, Eight Boom, Synthwave Chrome) and vary hat/ghost-snare velocities." },
            { "Dish Soap WaveTable",
              "Polyphonic wavetable synth with morphing tables, unison, sub-oscillator, pre-filter drive, stereo chorus, filter envelope and LFOs; good for modern bass, leads, plucks and lush pads.",
              nullptr, "Level", "linear", nullptr,
              "Always load a factory program (Init is a single static wave); automate Position or Cutoff for evolving motion." },
            { "Dish Soap Guitar",
              "Modelled electric guitar with strum, chug, chord and 8 tuning modes, RLC resonant pickups (Classic/Humbucker/Single Coil), pluck-tension pitch bloom, fret & slide noise, two-plane string shimmer, and Mod-Wheel/knob finger vibrato; notes 24-27 are articulation keyswitches, not pitches.",
              nullptr, "Level", "dB", nullptr,
              "Outputs a raw DI guitar signal: always insert Dish Soap Amp immediately after it. Try Studio: Strat Glass, Studio: LP Vintage Rock, Studio: Expressive Lead, Metal: Modern Djent DI, or Acoustic: Shimmer Strum." },
            { "Dish Soap Keys",
              "Keys synth with a six-operator FM engine (electric pianos, bells, mallets, basses) and a drawbar tonewheel organ engine, plus built-in Warmth, Stereo Chorus and Studio Room.",
              nullptr, "Output", "linear", nullptr,
              "Try EP: Lush Suitcase, EP: Dream Tines, Bell: Cathedral or Organ: Studio Room for ready-to-mix studio keys." },
            { "Dish Soap Circuit",
              "Circuit-bent toy keyboard and modular bend playground with 7 toy voices (Classic Dual, Kitty Meow, Toy Piano, Cheap FM, Plastic Organ, Speak & Bend, Toy Brass), Clock Starve, Pin Short XOR, Loop Freeze, Toy Speaker, Body Contact pad, and 8 Mystery macro routes.",
              nullptr, "Output Level", "linear", nullptr,
              "Try Kitty: Classic Meow, Kitty: Bent Pedal Meow, Toy: Casio SK-1 Stutter, or Toy: Speak & Bend; run into Dish Soap Amp for wild bent-toy-through-pedal textures." },
            { "Dish Soap Bass",
              "Monophonic bass synth with sub oscillator, legato glide, filter envelope, growl and pluck; good for basslines.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix bass engine with 32 presets (808, Reese, Funk Snap, Picked DI, Acid); write monophonic lines in MIDI 28-52." },
            { "Dish Soap Organ",
              "Tonewheel organ with nine drawbars, percussion, key click, scanner vibrato and rotary speaker; good for jazz, gospel, rock.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix organ with built-in rotary speaker; load a preset matching jazz, gospel, rock or soul." },
            { "Soap Bubbles",
              "Four-layer morphing pad synth with slow motion, drift, shimmer and built-in diffuse reverb; good for lush evolving pads.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix lush stereo pad with built-in reverb; write long held chords (2-4 bars) in MIDI 48-72." },
            { "Dish Soap Drone Machine",
              "Four-engine drone that plays while MIDI notes (or the sustain pedal) are held and fades out after them; notes move its pitch. Set Play to Always for a free-running drone latched at Base Note.",
              nullptr, "Output", "dB", "Play;Base Note" },
            { "Electric Garden",
              "Modelled electric piano (tine, reed, clav) with amp, tremolo, chorus and room; good for classic EP and clav parts.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix vintage EP/clav with built-in amp, tremolo, chorus and room; preferred over Init synth patches for soulful chords." },
            { "Operator Arcade",
              "Six-operator FM synth with free routing, mutation, filter and built-in chorus, delay and reverb; good for FM bells and bass.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix FM synth with built-in chorus, delay and reverb; great for shimmering bells, plucks and punchy FM basses." },
            { "Cabinet of Things",
              "Modelled struck and plucked objects (kalimba, marimba, handpan, bell, harp, prepared) played chromatically; for melodies.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix organic acoustic percussion/mallets/harp; great for realistic melodic hooks and atmospheric arps." },
            { "Wire Choir",
              "String-machine ensemble synth with 16/8/4 foot registers, brass, ensemble chorus and phaser; good for vintage string pads.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix lush vintage strings with built-in ensemble chorus and phaser." },
            { "Breath Engine",
              "Modelled wind instruments (flute, clarinet, sax, brass, hybrid) with breath, reed, growl and vibrato; good for solo lines.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix expressive solo winds and brass; vary note velocities and lengths for realistic phrasing." },
            { "Ghost Choir",
              "Formant choir and whisper synth with vowel motion, section size and crypt space; good for eerie vocal pads.",
              nullptr, "Output", "dB", nullptr,
              "Ready-to-mix cinematic vocal choir with built-in crypt space; write slow sustained harmonies." },
            { "Particle Sampler",
              "Granular sampler played by MIDI; starts with a generated source and its editor can record up to 20 s of audio input.",
              nullptr, "Gain", "dB" },
        };
        return guides;
    }

    inline const BundledPluginGuide* findBundledPluginGuide (const juce::String& product)
    {
        for (const auto& guide : bundledPluginGuides())
            if (product == guide.product)
                return &guide;
        return nullptr;
    }
}
