#include "Sampler.h"
#include "core/StarterContent.h"
#include "core/WaveEditor.h"
#include "core/PluginUI.h"
#include "core/ParameterId.h"
#include <map>
#include <initializer_list>
#include <tuple>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // ── Voice ───────────────────────────────────────────────────────────────────
    void SamplerVoice::startNote (int midiNote, float velocity, juce::SynthesiserSound*, int wheel)
    {
        expression.startNote (expressionSource.expressionForChannel (
                                  expressionSource.channelForStartingVoice()), wheel);
        double sourceRate = 44100.0;
        dsp::SampleSettings settings;
        if (! owner.prepareVoice (midiNote, velocity, held, sourceRate, settings))
        {
            clearCurrentNote();
            return;
        }
        voice.start (held.get(), sourceRate, midiNote, velocity, settings);
        voice.setExpression (expression.pitchBendSemitones(), expression.modWheel(),
                             expression.pressure(), expression.timbre());
    }

    void SamplerVoice::renderNextBlock (juce::AudioBuffer<float>& out, int start, int num)
    {
        voice.updateLiveSettings (owner.currentSettings);
        voice.setExpression (expression.pitchBendSemitones(), expression.modWheel(),
                             expression.pressure(), expression.timbre());
        voice.renderAdd (out, start, num);
        if (! voice.isActive())
            clearCurrentNote();
    }

    // ── Processor ───────────────────────────────────────────────────────────────
    APVTS::ParameterLayout SamplerProcessor::layout()
    {
        using namespace juce;
        auto pct = [] (float lo, float hi, float def, float step = 0.001f, float skew = 1.0f)
        { juce::ignoreUnused (def); return NormalisableRange<float> (lo, hi, step, skew); };

        APVTS::ParameterLayout l;
        // Pitch / output.
        l.add (std::make_unique<AudioParameterInt>   (ParameterID { "root", 1 }, "Root", 0, 127, 60));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "tune", 1 }, "Tune", pct (-24.0f, 24.0f, 0.0f, 0.01f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fine", 1 }, "Fine", pct (-100.0f, 100.0f, 0.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Gain", pct (-24.0f, 6.0f, 0.0f, 0.1f), -7.9f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "pan", 1 }, "Pan", pct (-1.0f, 1.0f, 0.0f), 0.0f));
        // Amp envelope.
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "att", 1 }, "Attack", pct (0.0f, 4.0f, 0.001f, 0.001f, 0.4f), 0.001f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dec", 1 }, "Decay", pct (0.0f, 4.0f, 0.05f, 0.001f, 0.4f), 0.05f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sus", 1 }, "Sustain", pct (0.0f, 1.0f, 1.0f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rel", 1 }, "Release", pct (0.0f, 4.0f, 0.1f, 0.001f, 0.4f), 0.1f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "velsens", 1 }, "Velocity Sensitivity", pct (0.0f, 1.0f, 1.0f), 1.0f));
        // Filter.
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "filteron", 1 }, "Filter", false));
        l.add (std::make_unique<AudioParameterChoice>(ParameterID { "filtertype", 1 }, "Filter Type", StringArray { "LP", "HP", "BP" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "cutoff", 1 }, "Cutoff", pct (20.0f, 20000.0f, 20000.0f, 1.0f, 0.3f), 20000.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "reso", 1 }, "Resonance", pct (0.0f, 1.0f, 0.0f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fenvamt", 1 }, "Filter Envelope Amount", pct (-4.0f, 4.0f, 0.0f, 0.01f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "keytrack", 1 }, "Filter Key Follow", pct (0.0f, 1.0f, 0.0f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "veltofilter", 1 }, "Velocity to Filter", pct (0.0f, 4.0f, 0.0f, 0.01f), 0.0f));
        // Filter envelope.
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fatt", 1 }, "Filter Attack", pct (0.0f, 4.0f, 0.005f, 0.001f, 0.4f), 0.005f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fdec", 1 }, "Filter Decay", pct (0.0f, 4.0f, 0.2f, 0.001f, 0.4f), 0.2f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fsus", 1 }, "Filter Sustain", pct (0.0f, 1.0f, 0.4f), 0.4f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "frel", 1 }, "Filter Release", pct (0.0f, 4.0f, 0.2f, 0.001f, 0.4f), 0.2f));
        // LFO.
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lforate", 1 }, "LFO Rate", pct (0.01f, 20.0f, 5.0f, 0.01f, 0.4f), 5.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lfodepth", 1 }, "LFO Depth", pct (0.0f, 1.0f, 0.0f), 0.0f));
        l.add (std::make_unique<AudioParameterChoice>(ParameterID { "lfotarget", 1 }, "LFO Target", StringArray { "Filter", "Pitch", "Amp" }, 0));
        // Playback / loop.
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "loop", 1 }, "Loop", false));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "pingpong", 1 }, "Ping-pong", false));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "reverse", 1 }, "Reverse", false));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "xfade", 1 }, "Loop Crossfade", pct (0.0f, 0.5f, 0.0f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "loopstart", 1 }, "Loop Start", pct (0.0f, 1.0f, 0.0f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "loopend", 1 }, "Loop End", pct (0.0f, 1.0f, 1.0f), 1.0f));
        // Granular mode is appended so every existing parameter ID/index and
        // saved state remains compatible.
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "granular", 1 }, "Granular", false));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "grainfreeze", 1 }, "Freeze Position", true));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grainsize", 1 }, "Grain Size", pct (5.0f, 400.0f, 80.0f, 0.1f, 0.45f), 80.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "graindensity", 1 }, "Grain Density", pct (1.0f, 80.0f, 18.0f, 0.1f, 0.55f), 18.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grainpos", 1 }, "Grain Position", pct (0.0f, 1.0f, 0.5f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grainspray", 1 }, "Grain Spray", pct (0.0f, 1.0f, 0.1f), 0.1f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grainpitch", 1 }, "Pitch Jitter", pct (0.0f, 24.0f, 0.0f, 0.01f, 0.55f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grainspread", 1 }, "Stereo Spread", pct (0.0f, 1.0f, 0.5f), 0.5f));

        // Local modulation matrix, appended after granular so every existing
        // parameter ID/index and saved automation lane remains stable. LFO 1
        // shares the legacy `lforate`; the old depth/target route remains a
        // useful quick-mod control and keeps old programs bit-compatible.
        const StringArray lfoShapes { "Sine", "Triangle", "Saw", "Square", "Random" };
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfo1shape", 1 },
                   "LFO 1 Shape", lfoShapes, 0));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfo2shape", 1 },
                   "LFO 2 Shape", lfoShapes, 1));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lfo2rate", 1 },
                   "LFO 2 Rate", pct (0.01f, 20.0f, 0.25f, 0.01f, 0.4f), 0.25f));
        const StringArray modSources { "Off", "LFO 1", "LFO 2", "Filter Env", "Amp Env",
                                       "Velocity", "Mod Wheel", "Pressure", "Timbre (CC74)" };
        const StringArray modDestinations { "Pitch", "Cutoff", "Resonance", "Pan",
                                            "Level", "Grain Position" };
        for (int slot = 1; slot <= 4; ++slot)
        {
            const auto number = String (slot);
            l.add (std::make_unique<AudioParameterChoice> (
                ParameterID { "mod" + number + "src", 1 }, "Modulation " + number + " Source",
                modSources, 0));
            l.add (std::make_unique<AudioParameterChoice> (
                ParameterID { "mod" + number + "dst", 1 }, "Modulation " + number + " Destination",
                modDestinations, 0));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { "mod" + number + "amt", 1 }, "Modulation " + number + " Amount",
                pct (-1.0f, 1.0f, 0.0f), 0.0f));
        }
        return l;
    }

    SamplerProcessor::SamplerProcessor (juce::String name, Kind kind)
        : PluginBase (std::move (name), layout(), kind)
    {
        activeZones.store (currentZones.get());
        formats.registerBasicFormats();
        synth.addSound (new SamplerSound());
        for (int i = 0; i < 16; ++i)
            synth.addVoice (new SamplerVoice (*this, synth));

        // These describe how the sampler *plays* whatever sample is loaded
        // (envelope, filter, loop behaviour) - they never reference a file, so
        // they stay useful no matter what the user drags in. Only the params a
        // preset actually shapes are listed; the rest keep their defaults.
        factoryPresets = {
            { "Init",           { { "att", 0.001f }, { "dec", 0.05f }, { "sus", 1.0f }, { "rel", 0.1f },
                                  { "filteron", 0.0f }, { "loop", 0.0f } } },
            // -- One-shots / percussive --
            { "One Shot",       { { "att", 0.0f },   { "dec", 4.0f },  { "sus", 1.0f }, { "rel", 0.02f },
                                  { "filteron", 0.0f }, { "loop", 0.0f }, { "velsens", 0.8f } } },
            { "Tight Hit",      { { "att", 0.0f },   { "dec", 0.18f }, { "sus", 0.0f }, { "rel", 0.05f },
                                  { "filteron", 0.0f }, { "loop", 0.0f }, { "velsens", 1.0f } } },
            { "Pluck",          { { "att", 0.001f }, { "dec", 0.35f }, { "sus", 0.2f }, { "rel", 0.2f },
                                  { "filteron", 1.0f }, { "filtertype", 0.0f }, { "cutoff", 6000.0f },
                                  { "reso", 0.2f }, { "fenvamt", 1.5f }, { "fdec", 0.25f }, { "fsus", 0.1f } } },
            // -- Sustained / tonal --
            { "Soft Pad",       { { "att", 0.8f },   { "dec", 1.0f },  { "sus", 0.9f }, { "rel", 1.2f },
                                  { "filteron", 1.0f }, { "cutoff", 4500.0f }, { "keytrack", 0.5f },
                                  { "loop", 1.0f }, { "xfade", 0.2f } } },
            { "Sustain Loop",   { { "att", 0.01f },  { "dec", 0.2f },  { "sus", 1.0f }, { "rel", 0.3f },
                                  { "loop", 1.0f }, { "xfade", 0.1f } } },
            { "Bowed Swell",    { { "att", 1.5f },   { "dec", 0.5f },  { "sus", 1.0f }, { "rel", 1.5f },
                                  { "loop", 1.0f }, { "pingpong", 1.0f }, { "xfade", 0.25f },
                                  { "lforate", 4.5f }, { "lfodepth", 0.15f }, { "lfotarget", 2.0f } } },
            // -- Filtered / character --
            { "Filter Sweep",   { { "att", 0.005f }, { "dec", 1.2f },  { "sus", 0.7f }, { "rel", 0.4f },
                                  { "filteron", 1.0f }, { "filtertype", 0.0f }, { "cutoff", 300.0f },
                                  { "reso", 0.45f }, { "fenvamt", 3.0f }, { "fatt", 0.4f }, { "fdec", 1.5f },
                                  { "fsus", 0.6f } } },
            { "Dark Lo-Fi",     { { "att", 0.01f },  { "dec", 0.6f },  { "sus", 0.8f }, { "rel", 0.3f },
                                  { "filteron", 1.0f }, { "filtertype", 0.0f }, { "cutoff", 2200.0f },
                                  { "reso", 0.1f }, { "gain", -9.9f } } },
            { "Thin / Telephone", { { "att", 0.002f }, { "dec", 0.3f }, { "sus", 0.9f }, { "rel", 0.15f },
                                  { "filteron", 1.0f }, { "filtertype", 2.0f }, { "cutoff", 1600.0f },
                                  { "reso", 0.5f } } },
            { "Vel Filter",     { { "att", 0.002f }, { "dec", 0.4f },  { "sus", 0.8f }, { "rel", 0.25f },
                                  { "filteron", 1.0f }, { "cutoff", 900.0f }, { "veltofilter", 2.5f },
                                  { "velsens", 1.0f } } },
            // -- Effects --
            { "Reverse Sweep",  { { "reverse", 1.0f }, { "att", 0.0f }, { "dec", 4.0f }, { "sus", 1.0f },
                                  { "rel", 0.05f }, { "filteron", 0.0f } } },
            { "Wobble",         { { "att", 0.02f },  { "dec", 0.4f },  { "sus", 0.9f }, { "rel", 0.3f },
                                  { "loop", 1.0f },  { "xfade", 0.15f },
                                  { "lforate", 0.8f }, { "lfodepth", 0.6f }, { "lfotarget", 0.0f },
                                  { "filteron", 1.0f }, { "cutoff", 2500.0f }, { "reso", 0.35f } } },
            { "Vibrato",        { { "att", 0.05f },  { "dec", 0.3f },  { "sus", 1.0f }, { "rel", 0.3f },
                                  { "loop", 1.0f },  { "xfade", 0.1f },
                                  { "lforate", 5.5f }, { "lfodepth", 0.12f }, { "lfotarget", 1.0f } } },
            // -- Curated production roles --
            { "Vocal Chop",     { { "att", 0.0f }, { "dec", 0.22f }, { "sus", 0.15f }, { "rel", 0.06f },
                                  { "filteron", 1.0f }, { "filtertype", 1.0f }, { "cutoff", 120.0f },
                                  { "reso", 0.12f }, { "velsens", 0.9f }, { "gain", -9.4f } } },
            { "Drum Punch",     { { "att", 0.0f }, { "dec", 0.32f }, { "sus", 0.0f }, { "rel", 0.04f },
                                  { "filteron", 1.0f }, { "filtertype", 0.0f }, { "cutoff", 11000.0f },
                                  { "fenvamt", 1.2f }, { "fdec", 0.08f }, { "fsus", 0.0f },
                                  { "velsens", 1.0f }, { "gain", -8.9f } } },
            { "Ambient Cloud",  { { "att", 1.8f }, { "dec", 1.4f }, { "sus", 0.88f }, { "rel", 2.8f },
                                  { "filteron", 1.0f }, { "cutoff", 3600.0f }, { "reso", 0.18f },
                                  { "loop", 1.0f }, { "pingpong", 1.0f }, { "xfade", 0.32f },
                                  { "lforate", 0.18f }, { "lfodepth", 0.28f }, { "lfotarget", 0.0f },
                                  { "gain", -10.9f } } },
            { "Rhythmic Tremolo", { { "att", 0.01f }, { "dec", 0.3f }, { "sus", 0.9f }, { "rel", 0.25f },
                                  { "loop", 1.0f }, { "xfade", 0.12f }, { "lforate", 4.0f },
                                  { "lfodepth", 0.78f }, { "lfotarget", 2.0f }, { "gain", -9.9f } } },
            { "Velocity Bright", { { "att", 0.002f }, { "dec", 0.45f }, { "sus", 0.72f }, { "rel", 0.35f },
                                  { "filteron", 1.0f }, { "filtertype", 0.0f }, { "cutoff", 700.0f },
                                  { "veltofilter", 3.2f }, { "keytrack", 0.55f }, { "velsens", 0.85f },
                                  { "gain", -8.9f } } },
            { "Cinematic Reverse", { { "reverse", 1.0f }, { "att", 1.2f }, { "dec", 1.0f },
                                  { "sus", 0.75f }, { "rel", 1.4f }, { "filteron", 1.0f },
                                  { "cutoff", 5200.0f }, { "reso", 0.24f }, { "gain", -10.9f } } },
            // -- Granular roles (appended: original program indices stay stable) --
            { "Granular Freeze", { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 180.0f }, { "graindensity", 16.0f },
                                  { "grainpos", 0.5f }, { "grainspray", 0.025f },
                                  { "grainpitch", 0.0f }, { "grainspread", 0.72f },
                                  { "att", 0.08f }, { "rel", 1.4f }, { "gain", -10.9f } } },
            { "Dust Cloud",      { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 32.0f }, { "graindensity", 52.0f },
                                  { "grainpos", 0.42f }, { "grainspray", 0.78f },
                                  { "grainpitch", 7.0f }, { "grainspread", 1.0f },
                                  { "att", 0.015f }, { "rel", 0.8f }, { "gain", -13.9f } } },
            { "Frozen Choir",    { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 260.0f }, { "graindensity", 28.0f },
                                  { "grainpos", 0.5f }, { "grainspray", 0.16f },
                                  { "grainpitch", 0.35f }, { "grainspread", 0.9f },
                                  { "att", 0.7f }, { "rel", 2.6f }, { "filteron", 1.0f },
                                  { "cutoff", 5200.0f }, { "gain", -12.9f } } },
            { "Grain Scanner",   { { "granular", 1.0f }, { "grainfreeze", 0.0f },
                                  { "grainsize", 95.0f }, { "graindensity", 24.0f },
                                  { "grainpos", 0.0f }, { "grainspray", 0.06f },
                                  { "grainpitch", 0.2f }, { "grainspread", 0.65f },
                                  { "att", 0.03f }, { "rel", 0.9f }, { "gain", -11.4f } } },
            // -- Matrix roles (appended: every prior program index remains stable) --
            { "Dual LFO Drift",  { { "loop", 1.0f }, { "xfade", 0.18f },
                                  { "filteron", 1.0f }, { "cutoff", 4200.0f }, { "reso", 0.2f },
                                  { "lfo1shape", 1.0f }, { "lforate", 0.32f },
                                  { "lfo2shape", 0.0f }, { "lfo2rate", 0.11f },
                                  { "mod1src", 1.0f }, { "mod1dst", 1.0f }, { "mod1amt", 0.32f },
                                  { "mod2src", 2.0f }, { "mod2dst", 0.0f }, { "mod2amt", 0.055f },
                                  { "att", 0.18f }, { "rel", 1.2f }, { "gain", -10.9f } } },
            { "Wheel Morph Cloud", { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 155.0f }, { "graindensity", 22.0f },
                                  { "grainpos", 0.28f }, { "grainspray", 0.12f },
                                  { "grainspread", 0.82f }, { "filteron", 1.0f },
                                  { "cutoff", 2800.0f }, { "mod1src", 6.0f },
                                  { "mod1dst", 5.0f }, { "mod1amt", 0.9f },
                                  { "mod2src", 7.0f }, { "mod2dst", 1.0f }, { "mod2amt", 0.45f },
                                  { "mod3src", 8.0f }, { "mod3dst", 3.0f }, { "mod3amt", 0.7f },
                                  { "att", 0.12f }, { "rel", 1.8f }, { "gain", -11.9f } } },
            { "Velocity Animator", { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 72.0f }, { "graindensity", 30.0f },
                                  { "grainpos", 0.38f }, { "grainspray", 0.2f },
                                  { "filteron", 1.0f }, { "cutoff", 1200.0f },
                                  { "mod1src", 5.0f }, { "mod1dst", 1.0f }, { "mod1amt", 0.55f },
                                  { "mod2src", 5.0f }, { "mod2dst", 4.0f }, { "mod2amt", 0.28f },
                                  { "mod3src", 4.0f }, { "mod3dst", 5.0f }, { "mod3amt", 0.52f },
                                  { "att", 0.01f }, { "rel", 0.7f }, { "gain", -12.9f } } },
            { "Random Grain Orbit", { { "granular", 1.0f }, { "grainfreeze", 1.0f },
                                  { "grainsize", 110.0f }, { "graindensity", 38.0f },
                                  { "grainpos", 0.5f }, { "grainspray", 0.08f },
                                  { "grainpitch", 0.4f }, { "grainspread", 0.72f },
                                  { "lfo1shape", 4.0f }, { "lforate", 1.4f },
                                  { "lfo2shape", 0.0f }, { "lfo2rate", 0.19f },
                                  { "mod1src", 1.0f }, { "mod1dst", 5.0f }, { "mod1amt", 0.82f },
                                  { "mod2src", 2.0f }, { "mod2dst", 3.0f }, { "mod2amt", 0.75f },
                                  { "mod3src", 3.0f }, { "mod3dst", 1.0f }, { "mod3amt", 0.3f },
                                  { "att", 0.08f }, { "rel", 1.5f }, { "gain", -12.9f } } },
        };
        jassert (factoryPresets.size() == 28);
        jassert (validateFactoryPrograms().wasOk());
        if (kind == Kind::synth) setSingleSample (starter::glassReed());
    }

    void SamplerProcessor::prepareToPlay (double sampleRate, int)
    {
        synth.setCurrentPlaybackSampleRate (sampleRate);
    }

    void SamplerProcessor::pullSettings()
    {
        auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
        auto& s = currentSettings;
        s.rootNote      = (int) get ("root");
        s.tuneSemitones = get ("tune");
        s.fineCents     = get ("fine");
        s.gain          = juce::Decibels::decibelsToGain (get ("gain"));
        s.pan           = get ("pan");
        s.velSens       = get ("velsens");
        s.reverse       = get ("reverse") > 0.5f;
        s.loop          = get ("loop") > 0.5f;
        s.pingpong      = get ("pingpong") > 0.5f;
        s.loopXfade01   = get ("xfade");
        s.playStart01   = get ("loopstart");
        s.playEnd01     = get ("loopend");
        s.env = { get ("att"), get ("dec"), get ("sus"), get ("rel") };

        s.filterOn       = get ("filteron") > 0.5f;
        s.filterType     = (int) get ("filtertype");
        s.filterCutoff   = get ("cutoff");
        s.filterReso     = get ("reso");
        s.filterEnvAmt   = get ("fenvamt");
        s.filterKeytrack = get ("keytrack");
        s.velToFilter    = get ("veltofilter");
        s.filterEnv = { get ("fatt"), get ("fdec"), get ("fsus"), get ("frel") };

        s.lfoRate   = get ("lforate");
        s.lfoDepth  = get ("lfodepth");
        s.lfoTarget = (int) get ("lfotarget");

        s.granular        = get ("granular") > 0.5f;
        s.grainFreeze     = get ("grainfreeze") > 0.5f;
        s.grainSizeMs     = get ("grainsize");
        s.grainDensity    = get ("graindensity");
        s.grainPosition01 = get ("grainpos");
        s.grainSpray01    = get ("grainspray");
        s.grainPitchRandom = get ("grainpitch");
        s.grainStereo     = get ("grainspread");
        s.lfoShape[0] = (dsp::LfoShape) (int) get ("lfo1shape");
        s.lfoShape[1] = (dsp::LfoShape) (int) get ("lfo2shape");
        s.lfo2Rate = get ("lfo2rate");
        for (int slot = 0; slot < 4; ++slot)
        {
            const int number = slot + 1;   // a juce::String id would allocate on the audio thread
            s.modSlots[(size_t) slot].source = (dsp::ModSource) (int) get (
                ParameterId ("mod", number, "src"));
            s.modSlots[(size_t) slot].destination = (dsp::ModDestination) (int) get (
                ParameterId ("mod", number, "dst"));
            s.modSlots[(size_t) slot].amount = get (ParameterId ("mod", number, "amt"));
        }
    }

    void SamplerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullSettings();
        buffer.clear();
        synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());
    }

    void SamplerProcessor::publishZones (std::shared_ptr<std::vector<SamplerZone>> next)
    {
        if (next == nullptr)
            next = std::make_shared<std::vector<SamplerZone>>();
        for (auto& zone : *next)
            zone.mapping.normalize();

        // Publish an immutable snapshot. Readers announce the brief selection
        // window so old snapshots can be retired without locks or snapshot
        // shared_ptr traffic on the audio thread.
        std::shared_ptr<const std::vector<SamplerZone>> published = std::move (next);
        auto previous = std::move (currentZones);
        currentZones = std::move (published);
        activeZones.store (currentZones.get());
        if (previous != nullptr)
            retiredZoneSnapshots.push_back (std::move (previous));
        if (zoneReaders.load() == 0)
            retiredZoneSnapshots.clear();
        for (auto& counter : roundRobinCounters)
            counter.store (0, std::memory_order_relaxed);
        sendChangeMessage();
    }

    void SamplerProcessor::setSingleSample (LoadedAudio loaded)
    {
        if (loaded.buffer == nullptr) return;
        auto next = std::make_shared<std::vector<SamplerZone>>();
        SamplerZone zone;
        zone.sample = loaded.buffer;
        zone.sampleRate = loaded.sampleRate;
        zone.name = loaded.name.isNotEmpty() ? loaded.name : "(sample)";
        zone.mapping.rootNote = (int) apvts.getRawParameterValue ("root")->load();
        zone.useGlobalRoot = true;   // exact behavior of states saved before zones existed
        next->push_back (std::move (zone));
        publishZones (std::move (next));
    }

    void SamplerProcessor::loadSampleFile (const juce::File& file)
    {
        setSingleSample (loadAudioFile (formats, file));
    }

    int SamplerProcessor::inferRootNote (const juce::String& filename)
    {
        const auto text = filename.toUpperCase();
        auto pitchClass = [] (juce::juce_wchar c)
        {
            switch (c)
            {
                case 'C': return 0; case 'D': return 2; case 'E': return 4;
                case 'F': return 5; case 'G': return 7; case 'A': return 9;
                case 'B': return 11; default: return -1;
            }
        };

        for (int i = text.length() - 1; i >= 0; --i)
        {
            int pitch = pitchClass (text[i]);
            if (pitch < 0) continue;
            // In "Db3", the B belongs to the preceding note as a flat
            // accidental; do not reinterpret it as a later B3 match.
            if (text[i] == 'B' && i > 0 && pitchClass (text[i - 1]) >= 0)
                continue;
            int j = i + 1;
            if (j < text.length() && (text[j] == '#' || text[j] == 'B'))
            {
                pitch += text[j] == '#' ? 1 : -1;
                ++j;
            }
            bool negative = false;
            if (j < text.length() && text[j] == '-') { negative = true; ++j; }
            if (j >= text.length() || ! juce::CharacterFunctions::isDigit (text[j]))
                continue;
            int octave = text.substring (j).getIntValue();
            if (negative) octave = -octave;
            return juce::jlimit (0, 127, (octave + 1) * 12 + (pitch + 12) % 12);
        }
        return 60;
    }

    void SamplerProcessor::addZoneFile (const juce::File& file)
    {
        juce::Array<juce::File> files;
        files.add (file);
        addZoneFiles (files);
    }

    void SamplerProcessor::addZoneFiles (const juce::Array<juce::File>& files)
    {
        auto next = std::make_shared<std::vector<SamplerZone>> (*currentZones);
        const auto firstNew = next->size();
        for (const auto& file : files)
        {
            if ((int) next->size() >= 128) break;
            auto loaded = loadAudioFile (formats, file);
            if (loaded.buffer == nullptr) continue;
            SamplerZone zone;
            zone.sample = std::move (loaded.buffer);
            zone.sampleRate = loaded.sampleRate;
            zone.name = loaded.name;
            zone.mapping.rootNote = inferRootNote (file.getFileNameWithoutExtension());
            next->push_back (std::move (zone));
        }
        if (next->size() == firstNew) return;

        // Auto-map roots across the keyboard. Duplicate roots get the same
        // range and one RR group, which turns common C3_rr1/C3_rr2 naming into
        // useful behavior immediately.
        std::vector<int> roots;
        for (const auto& zone : *next) roots.push_back (zone.mapping.rootNote);
        std::sort (roots.begin(), roots.end());
        roots.erase (std::unique (roots.begin(), roots.end()), roots.end());
        int rrGroup = 1;
        for (const int root : roots)
        {
            const auto where = std::find (roots.begin(), roots.end(), root);
            const int ri = (int) std::distance (roots.begin(), where);
            const int low = ri == 0 ? 0 : (roots[(size_t) ri - 1] + root) / 2 + 1;
            const int high = ri + 1 == (int) roots.size()
                ? 127 : (root + roots[(size_t) ri + 1]) / 2;
            int duplicates = 0;
            for (auto i = firstNew; i < next->size(); ++i)
            {
                const auto& zone = (*next)[i];
                if (zone.mapping.rootNote == root) ++duplicates;
            }
            for (auto i = firstNew; i < next->size(); ++i)
            {
                auto& zone = (*next)[i];
                if (zone.mapping.rootNote == root)
                {
                    zone.mapping.keyLow = low;
                    zone.mapping.keyHigh = high;
                    zone.mapping.roundRobinGroup = duplicates > 1 ? rrGroup : 0;
                    zone.useGlobalRoot = false;
                }
            }
            if (duplicates > 1) rrGroup = rrGroup == 16 ? 1 : rrGroup + 1;
        }
        publishZones (std::move (next));
    }

    SamplerZoneImportResult SamplerProcessor::importSfzFile (const juce::File& sfzFile)
    {
        SamplerZoneImportResult result;
        if (! sfzFile.existsAsFile())
        {
            result.message = "The selected SFZ file no longer exists.";
            return result;
        }

        const auto parsed = parseSfz (sfzFile.loadFileAsString());
        result.invalidRegions = parsed.regionsWithoutSamples;
        if (parsed.regions.empty())
        {
            result.message = "No playable <region> entries with sample paths were found.";
            return result;
        }

        struct PendingZone
        {
            SamplerZone zone;
            int sourceGroup = 0, sequencePosition = 1;
        };
        std::vector<PendingZone> loadedZones;
        loadedZones.reserve (juce::jmin (parsed.regions.size(), (size_t) 128));

        auto defaultPath = parsed.defaultPath.trim().replaceCharacter ('\\', juce::File::getSeparatorChar());
        for (const auto& region : parsed.regions)
        {
            if ((int) loadedZones.size() >= 128) break;
            auto relativePath = region.samplePath.replaceCharacter ('\\', juce::File::getSeparatorChar());
            if (defaultPath.isNotEmpty() && ! juce::File::isAbsolutePath (relativePath))
                relativePath = defaultPath + juce::File::getSeparatorString() + relativePath;
            const auto sampleFile = juce::File::isAbsolutePath (relativePath)
                ? juce::File (relativePath)
                : sfzFile.getParentDirectory().getChildFile (relativePath);
            auto loaded = loadAudioFile (formats, sampleFile);
            if (loaded.buffer == nullptr)
            {
                ++result.missingFiles;
                continue;
            }

            PendingZone pending;
            pending.zone.sample = std::move (loaded.buffer);
            pending.zone.sampleRate = loaded.sampleRate;
            pending.zone.name = sampleFile.getFileNameWithoutExtension();
            pending.zone.mapping = region.mapping;
            pending.zone.useGlobalRoot = false;
            pending.sourceGroup = region.sourceGroup;
            pending.sequencePosition = region.sequencePosition;
            loadedZones.push_back (std::move (pending));
        }

        // SFZ seq_position defines round-robin order even when region entries
        // are written out of order in the source file.
        std::stable_sort (loadedZones.begin(), loadedZones.end(),
            [] (const PendingZone& a, const PendingZone& b)
            {
                const auto& am = a.zone.mapping;
                const auto& bm = b.zone.mapping;
                return std::tie (a.sourceGroup, am.keyLow, am.keyHigh,
                                 am.velocityLow, am.velocityHigh, a.sequencePosition)
                     < std::tie (b.sourceGroup, bm.keyLow, bm.keyHigh,
                                 bm.velocityLow, bm.velocityHigh, b.sequencePosition);
            });

        auto next = std::make_shared<std::vector<SamplerZone>>();
        next->reserve (loadedZones.size());
        for (auto& pending : loadedZones)
            next->push_back (std::move (pending.zone));
        result.imported = (int) next->size();
        if (result.imported == 0)
        {
            result.message = "None of the SFZ's referenced audio files could be loaded.";
            return result;
        }

        publishZones (std::move (next));
        result.message = "Imported " + juce::String (result.imported) + " zone"
                       + (result.imported == 1 ? juce::String() : juce::String ("s"));
        if (result.missingFiles > 0)
            result.message << "; " << result.missingFiles << " missing or unsupported sample file"
                           << (result.missingFiles == 1 ? "" : "s");
        if (result.invalidRegions > 0)
            result.message << "; " << result.invalidRegions << " region"
                           << (result.invalidRegions == 1 ? "" : "s") << " had no sample path";
        result.message << ".";
        return result;
    }

    SamplerZoneImportResult SamplerProcessor::importExsFile (const juce::File& exsFile)
    {
        SamplerZoneImportResult result;
        if (! exsFile.existsAsFile())
        {
            result.message = "The selected EXS file no longer exists.";
            return result;
        }

        juce::MemoryBlock fileData;
        if (! exsFile.loadFileAsData (fileData))
        {
            result.message = "The EXS instrument could not be read.";
            return result;
        }
        const auto parsed = parseExs (fileData);
        result.invalidRegions = parsed.malformedBlocks + parsed.unknownBlocks;
        if (! parsed.succeeded())
        {
            result.message = parsed.error.isNotEmpty() ? parsed.error
                                                       : "No playable EXS zones were found.";
            return result;
        }

        struct PendingZone
        {
            SamplerZone zone;
            int rrPosition = 0;
        };
        std::vector<PendingZone> loadedZones;
        loadedZones.reserve (juce::jmin (parsed.zones.size(), (size_t) 128));
        std::map<std::tuple<int, int, int, int>, int> rrGroups;
        int nextRoundRobinGroup = 1;
        juce::File previousFolder;

        for (const auto& source : parsed.zones)
        {
            if ((int) loadedZones.size() >= 128) break;
            auto mapping = source.mapping;
            const auto groupIt = parsed.groups.find (source.groupIndex);
            const ExsGroupSpec* group = groupIt == parsed.groups.end() ? nullptr : &groupIt->second;
            if (group != nullptr)
            {
                if (group->muted || group->releaseTrigger)
                {
                    ++result.invalidRegions;
                    continue;
                }
                mapping.keyLow = juce::jmax (mapping.keyLow, group->keyLow);
                mapping.keyHigh = juce::jmin (mapping.keyHigh, group->keyHigh);
                mapping.velocityLow = juce::jmax (mapping.velocityLow, juce::jmax (1, group->velocityLow));
                mapping.velocityHigh = juce::jmin (mapping.velocityHigh, juce::jmax (1, group->velocityHigh));
                mapping.gainDb += (float) group->volumeDb;
                if (mapping.keyLow > mapping.keyHigh || mapping.velocityLow > mapping.velocityHigh)
                {
                    ++result.invalidRegions;
                    continue;
                }
                if (group->roundRobin)
                {
                    const auto key = std::make_tuple (mapping.keyLow, mapping.keyHigh,
                                                      mapping.velocityLow, mapping.velocityHigh);
                    auto [it, inserted] = rrGroups.emplace (key, nextRoundRobinGroup);
                    if (inserted) nextRoundRobinGroup = nextRoundRobinGroup == 16 ? 1
                                                                                  : nextRoundRobinGroup + 1;
                    mapping.roundRobinGroup = it->second;
                }
            }

            const auto sampleIt = std::find_if (parsed.samples.begin(), parsed.samples.end(),
                [&] (const ExsSampleSpec& sample) { return sample.id == source.sampleIndex; });
            if (sampleIt == parsed.samples.end())
            {
                ++result.missingFiles;
                continue;
            }
            const auto sampleFile = resolveExsSampleFile (exsFile, *sampleIt, previousFolder);
            auto loaded = loadAudioFile (formats, sampleFile);
            if (loaded.buffer == nullptr)
            {
                ++result.missingFiles;
                continue;
            }
            previousFolder = sampleFile.getParentDirectory();

            const int sampleLength = loaded.buffer->getNumSamples();
            const int playStart = juce::jlimit (0, sampleLength - 1, source.sampleStart);
            const int declaredEnd = source.sampleEnd > playStart ? source.sampleEnd : sampleLength;
            const int playEnd = juce::jlimit (playStart + 1, sampleLength, declaredEnd);
            const int loopStart = juce::jlimit (playStart, playEnd - 1, source.loopStart);
            const int loopEnd = juce::jlimit (loopStart + 1, playEnd,
                                               source.loopEnd > loopStart ? source.loopEnd : playEnd);

            PendingZone pending;
            pending.zone.sample = std::move (loaded.buffer);
            pending.zone.sampleRate = loaded.sampleRate;
            pending.zone.name = source.name.isNotEmpty() ? source.name
                : sampleFile.getFileNameWithoutExtension();
            pending.zone.mapping = mapping;
            pending.zone.useGlobalRoot = false;
            pending.zone.usePlaybackOverride = true;
            pending.zone.pitchTracking = source.pitchTracking;
            pending.zone.oneShot = source.oneShot;
            pending.zone.reverse = source.reverse || source.loopDirection == 1;
            pending.zone.loop = source.loop;
            pending.zone.pingpong = source.loopDirection == 2;
            pending.zone.loopUntilRelease = source.loopPlayToEndOnRelease;
            pending.zone.playStart01 = (double) playStart / (double) sampleLength;
            pending.zone.playEnd01 = (double) playEnd / (double) sampleLength;
            pending.zone.loopStart01 = (double) loopStart / (double) sampleLength;
            pending.zone.loopEnd01 = (double) loopEnd / (double) sampleLength;
            const auto xfadeFrames = source.loopCrossfadeMs * loaded.sampleRate / 1000.0;
            pending.zone.loopXfade01 = (float) juce::jlimit (0.0, 0.5,
                xfadeFrames / (double) juce::jmax (1, loopEnd - loopStart));
            const float zonePan = (float) source.pan / 50.0f;
            const float groupPan = group != nullptr ? (float) group->pan / 50.0f : 0.0f;
            pending.zone.pan = juce::jlimit (-1.0f, 1.0f, zonePan + groupPan);
            pending.rrPosition = group != nullptr ? juce::jmax (0, group->roundRobinPosition) : 0;
            loadedZones.push_back (std::move (pending));
        }

        std::stable_sort (loadedZones.begin(), loadedZones.end(),
            [] (const PendingZone& a, const PendingZone& b)
            {
                return std::tie (a.zone.mapping.roundRobinGroup, a.zone.mapping.keyLow,
                                 a.zone.mapping.keyHigh, a.zone.mapping.velocityLow,
                                 a.zone.mapping.velocityHigh, a.rrPosition)
                     < std::tie (b.zone.mapping.roundRobinGroup, b.zone.mapping.keyLow,
                                 b.zone.mapping.keyHigh, b.zone.mapping.velocityLow,
                                 b.zone.mapping.velocityHigh, b.rrPosition);
            });

        auto next = std::make_shared<std::vector<SamplerZone>>();
        next->reserve (loadedZones.size());
        for (auto& pending : loadedZones) next->push_back (std::move (pending.zone));
        result.imported = (int) next->size();
        if (result.imported == 0)
        {
            result.message = "None of the EXS instrument's sample files could be loaded.";
            return result;
        }

        publishZones (std::move (next));
        result.message = "Imported " + juce::String (result.imported) + " EXS zone"
                       + (result.imported == 1 ? juce::String() : juce::String ("s"));
        if (result.missingFiles > 0)
            result.message << "; " << result.missingFiles << " missing or unsupported sample file"
                           << (result.missingFiles == 1 ? "" : "s");
        if (result.invalidRegions > 0)
            result.message << "; skipped " << result.invalidRegions << " unsupported or invalid block"
                           << (result.invalidRegions == 1 ? "" : "s");
        result.message << ".";
        return result;
    }

    void SamplerProcessor::removeZone (int index)
    {
        if (! juce::isPositiveAndBelow (index, (int) currentZones->size())) return;
        auto next = std::make_shared<std::vector<SamplerZone>> (*currentZones);
        next->erase (next->begin() + index);
        publishZones (std::move (next));
    }

    void SamplerProcessor::updateZoneMapping (int index, dsp::SampleZoneSpec mapping)
    {
        if (! juce::isPositiveAndBelow (index, (int) currentZones->size())) return;
        mapping.normalize();
        auto next = std::make_shared<std::vector<SamplerZone>> (*currentZones);
        (*next)[(size_t) index].mapping = mapping;
        (*next)[(size_t) index].useGlobalRoot = false;
        publishZones (std::move (next));
    }

    int SamplerProcessor::getNumZones() const noexcept { return (int) currentZones->size(); }

    SamplerZone SamplerProcessor::getZone (int index) const
    {
        return juce::isPositiveAndBelow (index, (int) currentZones->size())
            ? (*currentZones)[(size_t) index] : SamplerZone {};
    }

    std::shared_ptr<const juce::AudioBuffer<float>> SamplerProcessor::getSample (int index) const
    {
        return juce::isPositiveAndBelow (index, (int) currentZones->size())
            ? (*currentZones)[(size_t) index].sample : nullptr;
    }

    juce::String SamplerProcessor::getSampleName() const
    {
        if (currentZones->empty()) return "(no sample)";
        if (currentZones->size() == 1) return currentZones->front().name;
        return juce::String ((int) currentZones->size()) + " zones";
    }

    bool SamplerProcessor::prepareVoice (
        int midiNote, float velocity,
        std::shared_ptr<const juce::AudioBuffer<float>>& heldSample,
        double& sourceRate, dsp::SampleSettings& settings) noexcept
    {
        struct ReadGuard
        {
            explicit ReadGuard (std::atomic<juce::uint32>& countIn) : count (countIn)
            { count.fetch_add (1); }
            ~ReadGuard() { count.fetch_sub (1); }
            std::atomic<juce::uint32>& count;
        } guard { zoneReaders };

        const auto* snapshot = activeZones.load();
        if (snapshot == nullptr || snapshot->empty())
            return false;
        const int velocityMidi = juce::jlimit (1, 127,
            (int) std::lround (velocity * 127.0f));

        // Use the best candidate's group to choose the relevant counter, then
        // run the allocation-free selector with that counter value.
        const int first = dsp::selectSampleZoneBy (*snapshot,
            [] (const SamplerZone& zone) -> const dsp::SampleZoneSpec&
            { return zone.mapping; }, midiNote, velocityMidi, 0);
        if (first < 0) return false;
        const int group = (*snapshot)[(size_t) first].mapping.roundRobinGroup;
        const auto counter = group > 0
            ? roundRobinCounters[(size_t) group].fetch_add (1, std::memory_order_relaxed)
            : 0;
        const int selected = dsp::selectSampleZoneBy (*snapshot,
            [] (const SamplerZone& zone) -> const dsp::SampleZoneSpec&
            { return zone.mapping; }, midiNote, velocityMidi, counter);
        if (selected < 0) return false;

        const auto& zone = (*snapshot)[(size_t) selected];
        if (zone.sample == nullptr) return false;
        heldSample = zone.sample;
        sourceRate = zone.sampleRate;
        settings = currentSettings;
        if (! zone.useGlobalRoot)
            settings.rootNote = zone.mapping.rootNote;
        if (! zone.pitchTracking)
            settings.rootNote = midiNote;
        settings.tuneSemitones += zone.mapping.tuneSemitones;
        settings.gain *= juce::Decibels::decibelsToGain (zone.mapping.gainDb);
        settings.pan = juce::jlimit (-1.0f, 1.0f, settings.pan + zone.pan);
        if (zone.usePlaybackOverride)
        {
            settings.reverse = zone.reverse;
            settings.loop = zone.loop;
            settings.pingpong = zone.pingpong;
            settings.oneShot = zone.oneShot;
            settings.loopUntilRelease = zone.loopUntilRelease;
            settings.playStart01 = zone.playStart01;
            settings.playEnd01 = zone.playEnd01;
            settings.useSeparateLoopRange = true;
            settings.loopStart01 = zone.loopStart01;
            settings.loopEnd01 = zone.loopEnd01;
            settings.loopXfade01 = zone.loopXfade01;
        }
        return true;
    }

    void SamplerProcessor::getStateInformation (juce::MemoryBlock& dest)
    {
        juce::XmlElement root ("DishSoapSampler");
        root.setAttribute ("version", 3);
        if (auto params = createParameterStateXml())
            root.addChildElement (new juce::XmlElement (*params));

        auto* zoneList = root.createNewChildElement ("Zones");
        for (const auto& zone : *currentZones)
        {
            auto* item = zoneList->createNewChildElement ("Zone");
            item->setAttribute ("name", zone.name);
            item->setAttribute ("rate", zone.sampleRate);
            item->setAttribute ("keyLow", zone.mapping.keyLow);
            item->setAttribute ("keyHigh", zone.mapping.keyHigh);
            item->setAttribute ("velLow", zone.mapping.velocityLow);
            item->setAttribute ("velHigh", zone.mapping.velocityHigh);
            item->setAttribute ("root", zone.mapping.rootNote);
            item->setAttribute ("rr", zone.mapping.roundRobinGroup);
            item->setAttribute ("tune", zone.mapping.tuneSemitones);
            item->setAttribute ("gainDb", zone.mapping.gainDb);
            item->setAttribute ("globalRoot", zone.useGlobalRoot);
            item->setAttribute ("playbackOverride", zone.usePlaybackOverride);
            item->setAttribute ("pitchTracking", zone.pitchTracking);
            item->setAttribute ("oneShot", zone.oneShot);
            item->setAttribute ("reverse", zone.reverse);
            item->setAttribute ("loop", zone.loop);
            item->setAttribute ("pingpong", zone.pingpong);
            item->setAttribute ("loopUntilRelease", zone.loopUntilRelease);
            item->setAttribute ("playStart", zone.playStart01);
            item->setAttribute ("playEnd", zone.playEnd01);
            item->setAttribute ("zoneLoopStart", zone.loopStart01);
            item->setAttribute ("zoneLoopEnd", zone.loopEnd01);
            item->setAttribute ("loopXfade", zone.loopXfade01);
            item->setAttribute ("zonePan", zone.pan);
            if (zone.sample != nullptr)
                item->addTextElement (encodeAudioBase64 (*zone.sample, zone.sampleRate));
        }
        copyXmlToBinary (root, dest);
    }

    void SamplerProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr) return;

        if (auto* params = xml->getChildByName ("PARAMS"))
            if (! restoreParameterStateXml (*params)) return;

        auto next = std::make_shared<std::vector<SamplerZone>>();
        if (auto* zoneList = xml->getChildByName ("Zones"))
            for (auto* item : zoneList->getChildWithTagNameIterator ("Zone"))
            {
                auto loaded = decodeAudioBase64 (formats, item->getAllSubText());
                if (loaded.buffer == nullptr) continue;
                SamplerZone zone;
                zone.sample = std::move (loaded.buffer);
                zone.sampleRate = item->getDoubleAttribute ("rate", 44100.0);
                zone.name = item->getStringAttribute ("name", "(sample)");
                zone.mapping.keyLow = item->getIntAttribute ("keyLow", 0);
                zone.mapping.keyHigh = item->getIntAttribute ("keyHigh", 127);
                zone.mapping.velocityLow = item->getIntAttribute ("velLow", 1);
                zone.mapping.velocityHigh = item->getIntAttribute ("velHigh", 127);
                zone.mapping.rootNote = item->getIntAttribute ("root", 60);
                zone.mapping.roundRobinGroup = item->getIntAttribute ("rr", 0);
                zone.mapping.tuneSemitones = (float) item->getDoubleAttribute ("tune", 0.0);
                zone.mapping.gainDb = (float) item->getDoubleAttribute ("gainDb", 0.0);
                zone.useGlobalRoot = item->getBoolAttribute ("globalRoot", false);
                zone.usePlaybackOverride = item->getBoolAttribute ("playbackOverride", false);
                zone.pitchTracking = item->getBoolAttribute ("pitchTracking", true);
                zone.oneShot = item->getBoolAttribute ("oneShot", false);
                zone.reverse = item->getBoolAttribute ("reverse", false);
                zone.loop = item->getBoolAttribute ("loop", false);
                zone.pingpong = item->getBoolAttribute ("pingpong", false);
                zone.loopUntilRelease = item->getBoolAttribute ("loopUntilRelease", false);
                zone.playStart01 = item->getDoubleAttribute ("playStart", 0.0);
                zone.playEnd01 = item->getDoubleAttribute ("playEnd", 1.0);
                zone.loopStart01 = item->getDoubleAttribute ("zoneLoopStart", 0.0);
                zone.loopEnd01 = item->getDoubleAttribute ("zoneLoopEnd", 1.0);
                zone.loopXfade01 = (float) item->getDoubleAttribute ("loopXfade", 0.0);
                zone.pan = (float) item->getDoubleAttribute ("zonePan", 0.0);
                next->push_back (std::move (zone));
            }

        // v1 state: one embedded Sample and global root control.
        if (next->empty())
            if (auto* samp = xml->getChildByName ("Sample"))
            {
                auto loaded = decodeAudioBase64 (formats, samp->getAllSubText());
                if (loaded.buffer != nullptr)
                {
                    loaded.sampleRate = samp->getDoubleAttribute ("rate", 44100.0);
                    loaded.name = samp->getStringAttribute ("name", "(no sample)");
                    SamplerZone zone;
                    zone.sample = std::move (loaded.buffer);
                    zone.sampleRate = loaded.sampleRate;
                    zone.name = loaded.name;
                    zone.mapping.rootNote = (int) apvts.getRawParameterValue ("root")->load();
                    zone.useGlobalRoot = true;
                    next->push_back (std::move (zone));
                }
            }
        publishZones (std::move (next));
    }

    // ── Editor ──────────────────────────────────────────────────────────────────
    // Progressive disclosure: a clean default surface (waveform + the essentials)
    // with an Advanced toggle that reveals the deep controls. The DSP is fully
    // pro; the surface stays simple and easy.
    class SamplerEditor : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          public juce::DragAndDropTarget,   // in-app browser drags ("file:")
                          private juce::ChangeListener,
                          private juce::Timer
    {
    public:
        explicit SamplerEditor (SamplerProcessor& p)
            : AudioProcessorEditor (p), proc (p)
        {
            setLookAndFeel (&lnf);
            setTitle ("Sampler");
            setDescription ("Sample and multi-zone instrument with mapping, envelopes, filtering, looping and granular clouds");
            proc.addChangeListener (this);

            addAndMakeVisible (loadButton);
            loadButton.setButtonText ("Replace...");
            loadButton.setTooltip ("Replace the current sample");
            loadButton.onClick = [this] { chooseFile(); };

            addAndMakeVisible (addZoneButton);
            addZoneButton.setButtonText ("Add zones...");
            addZoneButton.setTooltip ("Add one or more samples as mapped zones");
            addZoneButton.onClick = [this] { chooseZones(); };

            addAndMakeVisible (importSfzButton);
            importSfzButton.setButtonText ("SFZ...");
            importSfzButton.setTooltip ("Import an SFZ multisample map and its referenced audio files");
            importSfzButton.onClick = [this] { chooseSfz(); };

            addAndMakeVisible (importExsButton);
            importExsButton.setButtonText ("EXS...");
            importExsButton.setTooltip ("Import an EXS24 instrument and recover its referenced sample files");
            importExsButton.onClick = [this] { chooseExs(); };

            addAndMakeVisible (removeZoneButton);
            removeZoneButton.setButtonText ("Remove");
            removeZoneButton.setTooltip ("Remove the selected sample zone");
            removeZoneButton.onClick = [this]
            {
                if (selectedZone >= 0) proc.removeZone (selectedZone);
            };

            addAndMakeVisible (zoneBox);
            zoneBox.setColour (juce::ComboBox::backgroundColourId, surface);
            zoneBox.setColour (juce::ComboBox::textColourId, text);
            zoneBox.onChange = [this]
            {
                selectedZone = zoneBox.getSelectedId() - 1;
                refreshZoneControls();
            };

            addAndMakeVisible (nameLabel);
            nameLabel.setColour (juce::Label::textColourId, text);
            nameLabel.setText (proc.getSampleName(), juce::dontSendNotification);

            addAndMakeVisible (advancedButton);
            advancedButton.setColour (juce::TextButton::buttonColourId, surface);
            advancedButton.setColour (juce::TextButton::textColourOffId, accent);
            advancedButton.onClick = [this] { advancedShown = ! advancedShown; applyDisclosure(); };

            auto knob = [this] (const char* id, const char* name, bool adv)
            {
                auto& c = knobs[id];
                c.name = name; c.advanced = adv;
                c.slider = std::make_unique<juce::Slider> (
                    juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
                c.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 58, 14);
                c.slider->setColour (juce::Slider::rotarySliderFillColourId, accent);
                c.slider->setColour (juce::Slider::textBoxTextColourId, dim);
                c.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                c.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                addAndMakeVisible (*c.slider);
                c.attach = std::make_unique<APVTS::SliderAttachment> (proc.apvts, id, *c.slider);
            };
            // Essentials.
            knob ("tune", "Tune", false); knob ("gain", "Gain", false); knob ("pan", "Pan", false);
            knob ("att", "Attack", false); knob ("dec", "Decay", false); knob ("sus", "Sustain", false); knob ("rel", "Release", false);
            knob ("cutoff", "Cutoff", false); knob ("reso", "Resonance", false);
            // Advanced.
            knob ("root", "Root note", true); knob ("fine", "Fine tune", true);
            knob ("fenvamt", "Amount", true); knob ("keytrack", "Key follow", true); knob ("veltofilter", "By velocity", true);
            knob ("fatt", "Attack", true); knob ("fdec", "Decay", true); knob ("fsus", "Sustain", true); knob ("frel", "Release", true);
            // LFO 1's rate and its depth on the destination beside it, then
            // LFO 2's rate; the headings over them say which LFO.
            knob ("lforate", "Rate", true); knob ("lfodepth", "Depth", true);
            knob ("lfo2rate", "Rate", true);
            knob ("velsens", "Velocity", true); knob ("xfade", "Crossfade", true);
            knob ("grainsize", "Size", true); knob ("graindensity", "Density", true);
            knob ("grainpos", "Position", true); knob ("grainspray", "Spray", true);
            knob ("grainpitch", "Pitch spread", true); knob ("grainspread", "Stereo", true);
            knobs["grainsize"].slider->setTextValueSuffix (" ms");
            knobs["graindensity"].slider->setTextValueSuffix (" /s");
            knobs["grainpitch"].slider->setTextValueSuffix (" st");
            knobs["grainsize"].slider->setTooltip ("Length of each Hann-windowed grain. Only used while Granular is ticked.");
            knobs["graindensity"].slider->setTooltip ("Number of grains launched per second. Only used while Granular is ticked.");
            knobs["grainpos"].slider->setTooltip ("Source position inside the active waveform region. Only used while Granular is ticked.");
            knobs["grainspray"].slider->setTooltip ("Random source-position range around the grain position. Only used while Granular is ticked.");
            knobs["grainpitch"].slider->setTooltip ("Random pitch range applied independently to each grain. Only used while Granular is ticked.");
            knobs["grainspread"].slider->setTooltip ("Random stereo balance spread between grains. Only used while Granular is ticked.");

            // What each number is, as the voice uses it (dsp/SampleVoice.h):
            // Tune in semitones, Fine in cents, Gain in dB, envelope times in
            // seconds, Cutoff and the LFO rates in Hz, Amount and By velocity in the
            // octaves they move the cutoff, Root as a note name, Xfade as a
            // share of the loop length. The rest are amounts of the whole.
            {
                auto dial = [this] (const char* id) -> juce::Slider& { return *knobs[id].slider; };
                pui::showUnit (dial ("tune"), " st");
                pui::showUnit (dial ("fine"), " ct");
                pui::showUnit (dial ("gain"), " dB");
                for (auto* id : { "att", "dec", "rel", "fatt", "fdec", "frel" })
                    pui::showUnit (dial (id), " s");
                for (auto* id : { "sus", "fsus", "reso", "velsens", "keytrack", "lfodepth",
                                  "xfade", "grainpos", "grainspray", "grainspread" })
                    pui::showAsPercent (dial (id));
                pui::showAsFrequency (dial ("cutoff"));
                pui::showAsNote (dial ("root"));
                pui::showUnit (dial ("fenvamt"), " oct");
                pui::showUnit (dial ("veltofilter"), " oct");
                pui::showUnit (dial ("lforate"), " Hz");
                pui::showUnit (dial ("lfo2rate"), " Hz");

                // Pan: "C" in the middle, else how far left or right.
                auto& pan = dial ("pan");
                pan.textFromValueFunction = [] (double value)
                {
                    const int amount = juce::roundToInt (std::abs (value) * 100.0);
                    if (amount == 0) return juce::String ("C");
                    return juce::String (value < 0.0 ? "L" : "R") + juce::String (amount);
                };
                pan.valueFromTextFunction = [] (const juce::String& text)
                {
                    const double amount = text.retainCharacters ("0123456789.").getDoubleValue() / 100.0;
                    return text.containsIgnoreCase ("l") || text.contains ("-") ? -amount : amount;
                };
                pan.updateText();

                // When each of these is heard. timerCallback() fades them
                // while it is not.
                const char* needsFilter = " Only used while Filter is ticked.";
                dial ("cutoff").setTooltip (juce::String ("Filter cutoff.") + needsFilter);
                dial ("reso").setTooltip (juce::String ("Filter resonance.") + needsFilter);
                dial ("fenvamt").setTooltip (juce::String ("How far the filter envelope moves the cutoff, in octaves.") + needsFilter);
                dial ("keytrack").setTooltip (juce::String ("How much the cutoff follows the key played.") + needsFilter);
                dial ("veltofilter").setTooltip (juce::String ("How far a hard hit opens the cutoff, in octaves.") + needsFilter);
                dial ("velsens").setTooltip ("Velocity sensitivity: how much playing harder makes the note louder. "
                                             "At 0% every note plays at full level.");
                dial ("fine").setTooltip ("Fine tuning, in cents.");
                dial ("tune").setTooltip ("Tuning, in semitones.");
                for (auto* id : { "fatt", "fdec", "fsus", "frel" })
                    dial (id).setTooltip ("Filter envelope. Only used while Filter is ticked, "
                                          "or a modulation route has Filter Env as its source.");
                dial ("lfodepth").setTooltip ("How far LFO 1 moves the destination chosen beside it. "
                                              "With the destination Filter, only used while Filter is ticked.");
                dial ("lforate").setTooltip ("Rate of LFO 1. Only used while its Depth is above zero "
                                             "or a modulation route has LFO 1 as its source.");
                dial ("lfo2rate").setTooltip ("Rate of LFO 2. Only used while a modulation route has LFO 2 as its source.");
                dial ("xfade").setTooltip ("Crossfade over the loop seam, as a share of the loop. "
                                           "Only used while Loop is ticked, with Ping-pong and Granular unticked.");
            }

            auto combo = [this] (std::unique_ptr<juce::ComboBox>& box, const char* id, juce::StringArray items)
            {
                box = std::make_unique<juce::ComboBox>();
                box->addItemList (items, 1);
                box->setColour (juce::ComboBox::backgroundColourId, surface);
                box->setColour (juce::ComboBox::textColourId, text);
                addAndMakeVisible (*box);
                comboAttach.push_back (std::make_unique<APVTS::ComboBoxAttachment> (proc.apvts, id, *box));
            };
            // The same choices as the parameters', in plain words.
            combo (typeBox, "filtertype", { "Low-pass", "High-pass", "Band-pass" });
            combo (targetBox, "lfotarget", { "Filter", "Pitch", "Level" });
            advItems.push_back (targetBox.get());   // typeBox stays in the (essential) filter row
            combo (lfo1ShapeBox, "lfo1shape", { "Sine", "Triangle", "Saw", "Square", "Random" });
            combo (lfo2ShapeBox, "lfo2shape", { "Sine", "Triangle", "Saw", "Square", "Random" });
            lfo1ShapeBox->setName ("LFO 1 shape");
            lfo2ShapeBox->setName ("LFO 2 shape");
            targetBox->setName ("LFO 1 depth destination");
            targetBox->setTooltip ("What LFO 1's Depth moves: the filter cutoff, the pitch or the level.");
            advItems.push_back (lfo1ShapeBox.get());
            advItems.push_back (lfo2ShapeBox.get());
            typeBox->setTooltip ("Filter type. Only used while Filter is ticked.");
            lfo1ShapeBox->setTooltip ("Shape of LFO 1. Only used while its Depth is above zero "
                                      "or a modulation route has LFO 1 as its source.");
            lfo2ShapeBox->setTooltip ("Shape of LFO 2. Only used while a modulation route has LFO 2 as its source.");

            const juce::StringArray modSources {
                "Off", "LFO 1", "LFO 2", "Filter Env", "Amp Env", "Velocity",
                "Mod Wheel", "Pressure", "Timbre CC74" };
            const juce::StringArray modDestinations {
                "Pitch", "Cutoff", "Resonance", "Pan", "Level", "Grain Position" };
            for (int slot = 0; slot < 4; ++slot)
            {
                auto& route = modRoutes[(size_t) slot];
                route.source = std::make_unique<juce::ComboBox>();
                route.destination = std::make_unique<juce::ComboBox>();
                route.source->addItemList (modSources, 1);
                route.destination->addItemList (modDestinations, 1);
                route.source->setName ("Modulation route " + juce::String (slot + 1) + " source");
                route.destination->setName (
                    "Modulation route " + juce::String (slot + 1) + " destination");
                for (auto* box : { route.source.get(), route.destination.get() })
                {
                    box->setColour (juce::ComboBox::backgroundColourId, surface);
                    box->setColour (juce::ComboBox::textColourId, text);
                    addAndMakeVisible (*box);
                    advItems.push_back (box);
                }
                const auto number = juce::String (slot + 1);
                comboAttach.push_back (std::make_unique<APVTS::ComboBoxAttachment> (
                    proc.apvts, "mod" + number + "src", *route.source));
                comboAttach.push_back (std::make_unique<APVTS::ComboBoxAttachment> (
                    proc.apvts, "mod" + number + "dst", *route.destination));

                route.amount = std::make_unique<juce::Slider> (
                    juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
                route.amount->setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 18);
                route.amount->setColour (juce::Slider::trackColourId, accent);
                route.amount->setColour (juce::Slider::textBoxTextColourId, dim);
                route.amount->setColour (juce::Slider::textBoxOutlineColourId,
                                         juce::Colours::transparentBlack);
                route.amount->setTooltip (
                    "Bipolar route depth; negative values invert the modulation. "
                    "Not used while the route's source is Off.");
                route.destination->setTooltip (
                    "What this route moves. Not used while the route's source is Off.");
                route.amount->setName (
                    "Modulation route " + juce::String (slot + 1) + " amount");
                addAndMakeVisible (*route.amount);
                advItems.push_back (route.amount.get());
                route.amountAttach = std::make_unique<APVTS::SliderAttachment> (
                    proc.apvts, "mod" + number + "amt", *route.amount);
                pui::showAsPercent (*route.amount);   // -100% to 100% of the destination's full range
            }

            auto toggle = [this] (juce::ToggleButton& b, const char* id, const char* name, bool adv)
            {
                b.setButtonText (name);
                b.setColour (juce::ToggleButton::textColourId, dim);
                addAndMakeVisible (b);
                toggleAttach.push_back (std::make_unique<APVTS::ButtonAttachment> (proc.apvts, id, b));
                if (adv) advItems.push_back (&b);
            };
            toggle (filterOnButton, "filteron", "Filter", false);
            toggle (loopButton, "loop", "Loop", false);
            toggle (reverseButton, "reverse", "Reverse", false);
            toggle (pingpongButton, "pingpong", "Ping-pong", true);
            toggle (granularButton, "granular", "Granular", false);
            toggle (grainFreezeButton, "grainfreeze", "Freeze position", true);
            granularButton.setTooltip ("Switch from conventional sample playback to a bounded grain cloud");
            grainFreezeButton.setTooltip ("Hold the selected source position; disable to scan through the play region. "
                                          "Only used while Granular is ticked.");
            loopButton.setTooltip ("Loop between the start and end markers. Not used while Granular is ticked.");
            pingpongButton.setTooltip ("Play the loop forwards then backwards. "
                                       "Only used while Loop is ticked and Granular is not.");

            addAndMakeVisible (waveEditor);
            // The waveform also zooms with Ctrl + wheel; these are for a
            // pointer with no wheel.
            zoomOutButton.setButtonText ("-");
            zoomOutButton.setTitle ("Zoom the waveform out");
            zoomOutButton.setTooltip ("Zoom the waveform out");
            zoomOutButton.onClick = [this] { waveEditor.zoomBy (2.0); };
            addAndMakeVisible (zoomOutButton);
            zoomInButton.setButtonText ("+");
            zoomInButton.setTitle ("Zoom the waveform in");
            zoomInButton.setTooltip ("Zoom the waveform in, around the place last pressed");
            zoomInButton.onClick = [this] { waveEditor.zoomBy (0.5); };
            addAndMakeVisible (zoomInButton);
            waveEditor.setEnvMax (4.0f);
            waveEditor.setEnvelopeEditable (true);
            waveEditor.setSample (proc.getSample());
            waveEditor.onStartChanged = [this] (double v)
            { if (auto* param = proc.apvts.getParameter ("loopstart")) param->setValueNotifyingHost ((float) v); };
            waveEditor.onEndChanged = [this] (double v)
            { if (auto* param = proc.apvts.getParameter ("loopend")) param->setValueNotifyingHost ((float) v); };
            const auto envelopeId = [] (WaveEditor::EnvelopeParameter parameter)
            {
                return parameter == WaveEditor::EnvelopeParameter::attack ? "att"
                     : parameter == WaveEditor::EnvelopeParameter::decay ? "dec" : "sus";
            };
            waveEditor.onEnvelopeDragStarted = [this, envelopeId] (WaveEditor::EnvelopeParameter parameter)
            {
                if (auto* target = proc.apvts.getParameter (envelopeId (parameter)))
                    target->beginChangeGesture();
            };
            waveEditor.onEnvelopeDragEnded = [this, envelopeId] (WaveEditor::EnvelopeParameter parameter)
            {
                if (auto* target = proc.apvts.getParameter (envelopeId (parameter)))
                    target->endChangeGesture();
            };
            const auto setEnvelopeParameter = [this] (const char* id, float value)
            {
                if (auto* target = proc.apvts.getParameter (id))
                    target->setValueNotifyingHost (target->convertTo0to1 (value));
            };
            waveEditor.onAttackChanged = [setEnvelopeParameter] (float value)
            { setEnvelopeParameter ("att", value); };
            waveEditor.onDecayChanged = [setEnvelopeParameter] (float value)
            { setEnvelopeParameter ("dec", value); };
            waveEditor.onSustainChanged = [setEnvelopeParameter] (float value)
            { setEnvelopeParameter ("sus", value); };

            auto zoneControl = [this] (const char* id, const char* name,
                                       int lo, int hi)
            {
                auto& control = zoneControls[id];
                control.name = name;
                control.slider = std::make_unique<juce::Slider> (
                    juce::Slider::IncDecButtons, juce::Slider::TextBoxBelow);
                control.slider->setRange (lo, hi, 1);
                control.slider->setTextBoxStyle (
                    juce::Slider::TextBoxBelow, false, 48, 16);
                control.slider->setColour (juce::Slider::textBoxTextColourId, text);
                control.slider->setColour (
                    juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                control.slider->onValueChange = [this]
                {
                    if (! refreshingZone) commitZoneControls();
                };
                addAndMakeVisible (*control.slider);
            };
            zoneControl ("keyLow", "Lowest key", 0, 127);
            zoneControl ("root", "Root key", 0, 127);
            zoneControl ("keyHigh", "Highest key", 0, 127);
            zoneControl ("velLow", "Lowest velocity", 1, 127);
            zoneControl ("velHigh", "Highest velocity", 1, 127);
            zoneControl ("rr", "Round-robin group", 0, 16);
            zoneControls["keyLow"].slider->setTooltip ("The lowest key this zone plays on.");
            zoneControls["root"].slider->setTooltip ("The key at which this zone's sample plays at its own pitch.");
            zoneControls["keyHigh"].slider->setTooltip ("The highest key this zone plays on.");
            zoneControls["velLow"].slider->setTooltip ("The softest velocity this zone plays for.");
            zoneControls["velHigh"].slider->setTooltip ("The hardest velocity this zone plays for.");
            zoneControls["rr"].slider->setTooltip ("Zones in the same round-robin group take turns, one per note. 0 = not in a group.");
            zoneBox.setTooltip ("The zone the waveform and the row of zone settings show.");
            // A zone's keys are MIDI notes: show their names. Its velocities
            // (1 to 127) and round-robin group are plain numbers.
            for (auto* id : { "keyLow", "root", "keyHigh" })
                pui::showAsNote (*zoneControls[id].slider);

            refreshZoneList();
            applyDisclosure();
            startTimerHz (20);
        }

        ~SamplerEditor() override
        {
            stopTimer();
            proc.removeChangeListener (this);
            setLookAndFeel (nullptr);
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            nameLabel.setText (proc.getSampleName(), juce::dontSendNotification);
            refreshZoneList();
            repaint();
        }

        void timerCallback() override
        {
            auto g = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
            waveEditor.setMarkers (g ("loopstart"), g ("loopend"), g ("att"), g ("dec"), g ("sus"));
            const bool granular = g ("granular") > 0.5f;
            const double start = g ("loopstart"), end = g ("loopend");
            const double playSpan = juce::jmax (0.0, end - start);
            const double centre = start + playSpan * g ("grainpos");
            double grainWidth = 0.0;
            // The waveform's clock: how long the shown sample takes to play
            // at its zone's root note, where Tune, Fine and the zone's own
            // tuning set the speed (SampleVoice::start). The envelope is
            // drawn in that time.
            double playedSeconds = 0.0;
            bool reversed = g ("reverse") > 0.5f, loops = g ("loop") > 0.5f;
            if (juce::isPositiveAndBelow (selectedZone, proc.getNumZones()))
            {
                const auto zone = proc.getZone (selectedZone);
                if (zone.sample != nullptr && zone.sampleRate > 0.0)
                {
                    grainWidth = g ("grainsize") * 0.001 * zone.sampleRate
                               / juce::jmax (1, zone.sample->getNumSamples());
                    const double semitones = g ("tune") + g ("fine") / 100.0 + zone.mapping.tuneSemitones;
                    playedSeconds = zone.sample->getNumSamples()
                                  / (zone.sampleRate * std::pow (2.0, semitones / 12.0));
                }
                if (zone.usePlaybackOverride)   // an imported zone plays its own way (prepareVoice)
                {
                    reversed = zone.reverse;
                    loops = zone.loop;
                }
            }
            // Played straight through once, a place in the sample is also a
            // time. A loop or a grain cloud keeps the envelope's time but
            // the sample repeats under it.
            const bool playsOnce = ! loops && ! granular;
            waveEditor.setPlayedTime (playedSeconds, reversed, playsOnce);
            const int keyNow = playedSeconds <= 0.0 ? 0 : playsOnce ? 1 : 2;
            if (keyNow != waveKey)
            {
                waveKey = keyNow;
                repaint (waveKeyArea());
            }
            waveEditor.setGranularOverlay (
                granular, centre, playSpan * g ("grainspray"), grainWidth,
                g ("grainfreeze") > 0.5f);
            for (const char* id : { "grainsize", "graindensity", "grainpos",
                                    "grainspray", "grainpitch", "grainspread" })
                pui::setActive (*knobs[id].slider, granular);
            pui::setActive (grainFreezeButton, granular);

            // Everything else the voice ignores in the current state
            // (dsp/SampleVoice.h) is disabled and faded too.
            // The filter is skipped whole while Filter is unticked.
            const bool filterOn = g ("filteron") > 0.5f;
            for (const char* id : { "cutoff", "reso", "fenvamt", "keytrack", "veltofilter" })
                pui::setActive (*knobs[id].slider, filterOn);
            pui::setActive (*typeBox, filterOn);

            // A mod route with its source Off adds nothing, wherever it
            // points and whatever its amount.
            bool lfo1Routed = false, lfo2Routed = false, filterEnvRouted = false;
            for (auto& route : modRoutes)
            {
                const int source = route.source->getSelectedItemIndex();   // 0 Off, 1 LFO 1, 2 LFO 2, 3 Filter Env
                lfo1Routed = lfo1Routed || source == 1;
                lfo2Routed = lfo2Routed || source == 2;
                filterEnvRouted = filterEnvRouted || source == 3;
                pui::setActive (*route.destination, source > 0);
                pui::setActive (*route.amount, source > 0);
            }

            // The filter envelope moves the cutoff, and is also a mod source.
            for (const char* id : { "fatt", "fdec", "fsus", "frel" })
                pui::setActive (*knobs[id].slider, filterOn || filterEnvRouted);

            // The quick route sends LFO 1 to the filter, the pitch or the
            // level; to the filter it needs the filter. LFO 1 itself runs for
            // the quick route or a mod route, LFO 2 only for a mod route.
            const bool quickReaches = (int) g ("lfotarget") != 0 || filterOn;
            pui::setActive (*knobs["lfodepth"].slider, quickReaches);
            const bool lfo1Used = lfo1Routed || (quickReaches && g ("lfodepth") > 0.0f);
            pui::setActive (*knobs["lforate"].slider, lfo1Used);
            pui::setActive (*lfo1ShapeBox, lfo1Used);
            pui::setActive (*knobs["lfo2rate"].slider, lfo2Routed);
            pui::setActive (*lfo2ShapeBox, lfo2Routed);

            // A grain cloud does not loop; ping-pong is a way of looping; the
            // seam crossfade is for a forward loop only.
            const bool loopOn = g ("loop") > 0.5f, pingpong = g ("pingpong") > 0.5f;
            pui::setActive (loopButton, ! granular);
            pui::setActive (pingpongButton, loopOn && ! granular);
            pui::setActive (*knobs["xfade"].slider, loopOn && ! pingpong && ! granular);

            // The Root dial sets the root of a sample loaded on its own. A
            // zone with its own root ignores it, so say so instead of leaving
            // a dial that looks live and does nothing.
            const bool zoneHasItsOwnRoot = juce::isPositiveAndBelow (selectedZone, proc.getNumZones())
                                        && ! proc.getZone (selectedZone).useGlobalRoot;
            auto& rootDial = *knobs["root"].slider;
            if (rootDial.isEnabled() == zoneHasItsOwnRoot)
            {
                rootDial.setEnabled (! zoneHasItsOwnRoot);
                rootDial.setTooltip (zoneHasItsOwnRoot
                    ? "This zone has its own root note: set it with Root in the zone row"
                    : "The note at which the sample plays at its own pitch");
            }
        }

        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            if (files.isEmpty()) return false;
            for (const auto& path : files)
                if (! juce::File (path).hasFileExtension ("sfz;exs;exs24")
                    && ! proc.formats.getWildcardForAllFormats()
                            .containsIgnoreCase (juce::File (path).getFileExtension()))
                    return false;
            return true;
        }
        void filesDropped (const juce::StringArray& files, int, int) override
        {
            if (files.size() == 1 && juce::File (files[0]).hasFileExtension ("sfz"))
                showImportResult ("SFZ", proc.importSfzFile (juce::File (files[0])));
            else if (files.size() == 1 && juce::File (files[0]).hasFileExtension ("exs;exs24"))
                showImportResult ("EXS", proc.importExsFile (juce::File (files[0])));
            else if (files.size() == 1)
                proc.loadSampleFile (juce::File (files[0]));
            else
            {
                juce::Array<juce::File> dropped;
                for (const auto& path : files) dropped.add (juce::File (path));
                proc.addZoneFiles (dropped);
            }
        }

        // Same, for the host's in-app sound browser (JUCE-internal "file:" drag).
        bool isInterestedInDragSource (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            const auto p = d.description.toString();
            if (! p.startsWith ("file:")) return false;
            const auto file = juce::File (p.substring (5));
            return file.hasFileExtension ("sfz;exs;exs24")
                || proc.formats.getWildcardForAllFormats()
                       .containsIgnoreCase (file.getFileExtension());
        }
        void itemDropped (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            const auto p = d.description.toString();
            if (! p.startsWith ("file:")) return;
            const auto file = juce::File (p.substring (5));
            if (file.hasFileExtension ("sfz"))
                showImportResult ("SFZ", proc.importSfzFile (file));
            else if (file.hasFileExtension ("exs;exs24"))
                showImportResult ("EXS", proc.importExsFile (file));
            else
                proc.loadSampleFile (file);
        }

        void chooseFile()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Load a sample", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
                { if (safe != nullptr && fc.getResult().existsAsFile()) safe->proc.loadSampleFile (fc.getResult()); });
        }

        void chooseZones()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Add sampler zones", juce::File::getSpecialLocation (
                    juce::File::userMusicDirectory),
                proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    const auto results = fc.getResults();
                    if (! results.isEmpty()) safe->proc.addZoneFiles (results);
                });
        }

        void chooseSfz()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Import an SFZ instrument", juce::File::getSpecialLocation (
                    juce::File::userMusicDirectory), "*.sfz");
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().existsAsFile())
                        safe->showImportResult ("SFZ", safe->proc.importSfzFile (fc.getResult()));
                });
        }

        void chooseExs()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Import an EXS24 instrument", juce::File::getSpecialLocation (
                    juce::File::userMusicDirectory), "*.exs;*.exs24");
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().existsAsFile())
                        safe->showImportResult ("EXS", safe->proc.importExsFile (fc.getResult()));
                });
        }

        void showImportResult (const juce::String& format,
                               const SamplerZoneImportResult& result)
        {
            const auto icon = result.succeeded() ? juce::MessageBoxIconType::InfoIcon
                                                 : juce::MessageBoxIconType::WarningIcon;
            juce::AlertWindow::showMessageBoxAsync (icon,
                result.succeeded() ? format + " imported" : format + " import failed", result.message);
        }

        // What the waveform display's colours mean, on the row above it.
        static constexpr int waveKeyWidth = 336;
        juce::Rectangle<int> waveKeyArea() const
        {
            return { getWidth() - 10 - waveKeyWidth, topRowY + control + 4 + zoneRowShift(), waveKeyWidth, 20 };
        }

        void paintWaveKey (juce::Graphics& g)
        {
            if (waveKey == 0) return;   // nothing loaded: no traces to name
            // Played once through (1): the sample, what the envelope leaves
            // of it, and the envelope's level (top of the display = full
            // level) in the same time, as played at the zone's root note.
            // Looping or granular (2): the envelope is still in true time
            // from the note's start, but the sample repeats under it.
            struct Entry { juce::Colour colour; const char* name; };
            const std::array<Entry, 3> once {{ { pui::before, "Sample" }, { pui::after, "After envelope" },
                                               { pui::setPoint, "Envelope, at root note" } }};
            const std::array<Entry, 3> repeating {{ { pui::accent2, "Sample" },
                                                    { pui::setPoint, "Envelope over time (sample repeats)" },
                                                    { {}, nullptr } }};
            const auto& entries = waveKey == 1 ? once : repeating;
            const juce::Font font (juce::FontOptions (10.5f));   // as pui::legendKey measures
            int width = 0;
            for (const auto& entry : entries)
                if (entry.name != nullptr)
                    width += 10 + 5 + juce::GlyphArrangement::getStringWidthInt (font, entry.name) + 14;
            auto row = waveKeyArea();
            row.removeFromLeft (juce::jmax (0, row.getWidth() - width));   // against the right edge
            for (const auto& entry : entries)
                if (entry.name != nullptr)
                    pui::legendKey (g, row, entry.colour, entry.name);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (pui::accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (pui::text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Sampler", 38, 0, 260, 36, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SAMPLE INSTRUMENT"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            // The strip behind the row of buttons, deep enough to hold them.
            pui::card (g, { 4.0f, (float) topRowY - 4.0f, (float) getWidth() - 8.0f, (float) control + 6.0f });
            paintWaveKey (g);

            g.setColour (dim);
            g.setFont (juce::FontOptions (11.0f));
            for (auto& [id, c] : knobs)
                if (c.slider->isVisible())
                    g.drawText (c.name, c.labelArea, juce::Justification::centred);
            for (auto& [id, c] : zoneControls)
                g.drawText (c.name, c.labelArea, juce::Justification::centred);
            // The drop-downs' captions.
            for (auto& caption : captions)
                g.drawText (caption.text, caption.area, caption.justification);

            g.setColour (pui::accent);
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            for (auto& heading : sections)
                g.drawText (heading.text, heading.x, heading.y, 520, 12, juce::Justification::left);

            g.setColour (dim);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (size_t slot = 0; slot < modRoutes.size(); ++slot)
                if (modRoutes[slot].source != nullptr && modRoutes[slot].source->isVisible())
                    g.drawText (juce::String ((int) slot + 1), modRoutes[slot].labelArea,
                                juce::Justification::centred);
        }

        // Every button, drop-down and stepper is pui::knobgrid::control tall
        // and every dial has pui::knobgrid::dial of room. The rows are placed
        // from these, and the window's two sizes are worked out from them.
        static constexpr int control = pui::knobgrid::control;
        static constexpr int knobWidth = 66, knobHeight = 78, rowGap = 20;
        // In the narrow (compact) window the zone drop-down has a row of its
        // own under the buttons, so its long names are not cut short; every
        // row below moves down by this much. The wide window keeps it beside
        // the buttons.
        static constexpr int zoneRow = control + 6;
        static constexpr int topRowY = 42, waveY = topRowY + control + 28, waveHeight = 68;
        static constexpr int zoneY = waveY + waveHeight + 8, zoneHeight = 13 + 18 + control;
        static constexpr int soundY = zoneY + zoneHeight + 22;
        static constexpr int advancedButtonY = soundY + 2 * (knobHeight + rowGap);
        static constexpr int advancedY = advancedButtonY + control + 12;
        static constexpr int routePitch = control + 4;
        static constexpr int compactHeight = zoneRow + advancedButtonY + control + 10;
        // Three rows of dials. The modulation routes start under their
        // column names in the second row and end with the third.
        static constexpr int advancedHeight = advancedY + 12 + 2 * (knobHeight + rowGap) + knobHeight + 12;

        int zoneRowShift() const noexcept { return advancedShown ? 0 : zoneRow; }

        void resized() override
        {
            captions.clear();
            const int dy = zoneRowShift();
            loadButton.setBounds (8, topRowY, 86, control);
            addZoneButton.setBounds (98, topRowY, 92, control);
            importSfzButton.setBounds (194, topRowY, 64, control);
            importExsButton.setBounds (262, topRowY, 64, control);
            removeZoneButton.setBounds (330, topRowY, 68, control);
            if (advancedShown)
            {
                captions.push_back ({ "Zone", { 406, topRowY, 36, control }, juce::Justification::centredLeft });
                zoneBox.setBounds (442, topRowY, getWidth() - 450, control);
            }
            else
            {
                captions.push_back ({ "Zone", { 10, topRowY + zoneRow, 40, control }, juce::Justification::centredLeft });
                zoneBox.setBounds (52, topRowY + zoneRow, getWidth() - 60, control);
            }
            // The sample's name, then the key to the waveform display on the right.
            nameLabel.setBounds (10, topRowY + control + 4 + dy, getWidth() - 20 - waveKeyWidth, 20);
            waveEditor.setBounds (10, waveY + dy, getWidth() - 20 - 84, waveHeight);
            zoomOutButton.setBounds (getWidth() - 10 - 80, waveY + dy + (waveHeight - control) / 2, 38, control);
            zoomInButton.setBounds (getWidth() - 10 - 38, waveY + dy + (waveHeight - control) / 2, 38, control);

            const int kw = knobWidth, kh = knobHeight, gap = rowGap;
            sections.clear();

            auto place = [&] (std::initializer_list<const char*> ids, int x, int y)
            {
                for (auto* id : ids)
                {
                    auto& k = knobs[id];
                    juce::Rectangle<int> cell (x, y, kw, kh);
                    k.labelArea = cell.removeFromTop (14);
                    k.slider->setBounds (cell.reduced (4, 2));
                    x += kw;
                }
                return x;
            };

            // ── Essentials ───────────────────────────────────────────────
            // Each zone value is a read-out over a pair of full-size - / +
            // buttons.
            int zx = 10;
            const juce::String zoneOrder[] { "keyLow", "root", "keyHigh",
                                              "velLow", "velHigh", "rr" };
            for (const auto& id : zoneOrder)
            {
                auto& control_ = zoneControls[id];
                juce::Rectangle<int> cell (zx, zoneY + dy, 86, zoneHeight);
                control_.labelArea = cell.removeFromTop (13);
                control_.slider->setBounds (cell);
                zx += 88;
            }

            int y = soundY + dy;
            sections.push_back ({ 10, y - 12, "TUNING, LEVEL AND FILTER" });
            int xe = place ({ "tune", "gain", "pan" }, 10, y);
            // The filter switch, and under it the filter type with its caption.
            filterOnButton.setBounds (xe + 14, y, 140, control);
            captions.push_back ({ "Type", { xe + 14, y + control + 4, 36, control }, juce::Justification::centredLeft });
            typeBox->setBounds (xe + 50, y + control + 4, 104, control);
            place ({ "cutoff", "reso" }, xe + 162, y);

            y += kh + gap;
            sections.push_back ({ 10, y - 12, "VOLUME ENVELOPE" });
            xe = place ({ "att", "dec", "sus", "rel" }, 10, y);
            loopButton.setBounds (xe + 14, y, 100, control);
            reverseButton.setBounds (xe + 14, y + control + 4, 100, control);
            granularButton.setBounds (xe + 122, y, 120, control);

            y += kh + gap;
            advancedButton.setBounds (10, y, 150, control);

            // ── Advanced (only when shown) ───────────────────────────────
            if (advancedShown)
            {
                y = advancedY + 12;
                sections.push_back ({ 10, y - 12, "PITCH, VELOCITY AND LOOP" });
                xe = place ({ "root", "fine", "velsens", "xfade" }, 10, y);
                pingpongButton.setBounds (xe + 14, y + 20, 110, control);

                // Beside it, the two LFOs: each rate dial with its shape
                // drop-down, and LFO 1's depth with the destination it moves.
                // A drop-down's caption sits on the dials' name line and the
                // box level with the dials.
                auto dropDown = [this] (juce::ComboBox& box, const char* caption, int x, int y0)
                {
                    captions.push_back ({ caption, { x, y0, 96, 14 }, juce::Justification::centredLeft });
                    box.setBounds (x, y0 + 18, 96, control);
                    return x + 96;
                };
                int lx = 410;
                sections.push_back ({ lx, y - 12, "LFO 1" });
                lx = place ({ "lforate" }, lx, y);
                lx = dropDown (*lfo1ShapeBox, "Shape", lx + 6, y);
                lx = place ({ "lfodepth" }, lx + 6, y);
                lx = dropDown (*targetBox, "Depth moves", lx + 6, y);
                sections.push_back ({ lx + 12, y - 12, "LFO 2" });
                lx = place ({ "lfo2rate" }, lx + 12, y);
                dropDown (*lfo2ShapeBox, "Shape", lx + 6, y);

                y += kh + gap;
                sections.push_back ({ 10, y - 12, "FILTER ENVELOPE AND KEY FOLLOW" });
                place ({ "fenvamt", "keytrack", "veltofilter", "fatt", "fdec", "fsus", "frel" }, 10, y);

                // The modulation routes on the right of this row and the
                // next: column names, then one row per route.
                constexpr int mx = 550;
                sections.push_back ({ mx, y - 12, "MODULATION ROUTES" });
                captions.push_back ({ "Source", { mx + 22, y + 1, 104, 13 }, juce::Justification::centredLeft });
                captions.push_back ({ "Destination", { mx + 130, y + 1, 116, 13 }, juce::Justification::centredLeft });
                captions.push_back ({ "Amount", { mx + 250, y + 1, 132, 13 }, juce::Justification::centredLeft });
                int routeY = y + 16;
                for (size_t slot = 0; slot < modRoutes.size(); ++slot)
                {
                    auto& route = modRoutes[slot];
                    route.labelArea = { mx, routeY, 18, control };
                    route.source->setBounds (mx + 22, routeY, 104, control);
                    route.destination->setBounds (mx + 130, routeY, 116, control);
                    route.amount->setBounds (mx + 250, routeY, 132, control);
                    routeY += routePitch;
                }

                y += kh + gap;
                sections.push_back ({ 10, y - 12, "GRAIN CLOUD" });
                xe = place ({ "grainsize", "graindensity", "grainpos", "grainspray",
                              "grainpitch", "grainspread" }, 10, y);
                grainFreezeButton.setBounds (xe + 10, y + 20, 124, control);
            }
        }

    private:
        struct Knob
        {
            juce::String name;
            bool advanced = false;
            juce::Rectangle<int> labelArea;
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<APVTS::SliderAttachment> attach;
        };

        struct ZoneControl
        {
            juce::String name;
            juce::Rectangle<int> labelArea;
            std::unique_ptr<juce::Slider> slider;
        };

        struct ModRouteControl
        {
            juce::Rectangle<int> labelArea;
            std::unique_ptr<juce::ComboBox> source, destination;
            std::unique_ptr<juce::Slider> amount;
            std::unique_ptr<APVTS::SliderAttachment> amountAttach;
        };

        void refreshZoneList()
        {
            const int previous = selectedZone;
            refreshingZone = true;
            zoneBox.clear (juce::dontSendNotification);
            for (int i = 0; i < proc.getNumZones(); ++i)
            {
                const auto zone = proc.getZone (i);
                const auto& m = zone.mapping;
                juce::String label = juce::String (i + 1) + "  " + zone.name
                    + "  K" + juce::String (m.keyLow) + "-" + juce::String (m.keyHigh)
                    + "  V" + juce::String (m.velocityLow) + "-" + juce::String (m.velocityHigh);
                if (m.roundRobinGroup > 0) label += "  RR" + juce::String (m.roundRobinGroup);
                zoneBox.addItem (label, i + 1);
            }
            selectedZone = proc.getNumZones() > 0
                ? juce::jlimit (0, proc.getNumZones() - 1, previous < 0 ? 0 : previous)
                : -1;
            zoneBox.setSelectedId (selectedZone + 1, juce::dontSendNotification);
            refreshingZone = false;
            refreshZoneControls();
        }

        void refreshZoneControls()
        {
            refreshingZone = true;
            const bool valid = juce::isPositiveAndBelow (selectedZone, proc.getNumZones());
            removeZoneButton.setEnabled (valid);
            for (auto& [id, control] : zoneControls)
                control.slider->setEnabled (valid);
            if (valid)
            {
                const auto zone = proc.getZone (selectedZone);
                const auto& m = zone.mapping;
                zoneControls["keyLow"].slider->setValue (m.keyLow, juce::dontSendNotification);
                zoneControls["root"].slider->setValue (m.rootNote, juce::dontSendNotification);
                zoneControls["keyHigh"].slider->setValue (m.keyHigh, juce::dontSendNotification);
                zoneControls["velLow"].slider->setValue (m.velocityLow, juce::dontSendNotification);
                zoneControls["velHigh"].slider->setValue (m.velocityHigh, juce::dontSendNotification);
                zoneControls["rr"].slider->setValue (m.roundRobinGroup, juce::dontSendNotification);
                waveEditor.setSample (zone.sample);
            }
            else
                waveEditor.setSample (nullptr);
            refreshingZone = false;
        }

        void commitZoneControls()
        {
            if (! juce::isPositiveAndBelow (selectedZone, proc.getNumZones()))
                return;
            auto mapping = proc.getZone (selectedZone).mapping;
            mapping.keyLow = (int) zoneControls["keyLow"].slider->getValue();
            mapping.rootNote = (int) zoneControls["root"].slider->getValue();
            mapping.keyHigh = (int) zoneControls["keyHigh"].slider->getValue();
            mapping.velocityLow = (int) zoneControls["velLow"].slider->getValue();
            mapping.velocityHigh = (int) zoneControls["velHigh"].slider->getValue();
            mapping.roundRobinGroup = (int) zoneControls["rr"].slider->getValue();
            proc.updateZoneMapping (selectedZone, mapping);
        }

        void applyDisclosure()
        {
            advancedButton.setButtonText (advancedShown ? "Advanced  v" : "Advanced  >");
            for (auto& [id, k] : knobs)
                k.slider->setVisible (! k.advanced || advancedShown);
            for (auto* c : advItems)
                c->setVisible (advancedShown);
            setSize (advancedShown ? 940 : 560, advancedShown ? advancedHeight : compactHeight);
            resized();
            repaint();
        }

        SamplerProcessor& proc;
        juce::TextButton zoomOutButton, zoomInButton, loadButton, addZoneButton, importSfzButton, importExsButton,
                         removeZoneButton, advancedButton;
        juce::Label nameLabel;
        juce::ComboBox zoneBox;
        WaveEditor waveEditor;
        std::map<juce::String, Knob> knobs;
        std::map<juce::String, ZoneControl> zoneControls;
        std::unique_ptr<juce::ComboBox> typeBox, targetBox, lfo1ShapeBox, lfo2ShapeBox;
        std::array<ModRouteControl, 4> modRoutes;
        juce::ToggleButton filterOnButton, loopButton, pingpongButton, reverseButton,
                           granularButton, grainFreezeButton;
        std::vector<std::unique_ptr<APVTS::ComboBoxAttachment>> comboAttach;
        std::vector<std::unique_ptr<APVTS::ButtonAttachment>> toggleAttach;
        std::vector<juce::Component*> advItems;
        struct Heading { int x = 10, y = 0; juce::String text; };
        std::vector<Heading> sections;
        struct Caption { juce::String text; juce::Rectangle<int> area; juce::Justification justification; };
        std::vector<Caption> captions;   // what each drop-down chooses
        std::unique_ptr<juce::FileChooser> chooser;
        bool advancedShown = false;
        bool refreshingZone = false;
        int selectedZone = -1;
        int waveKey = 0;   // which key the waveform display has: 0 none, 1 played once, 2 looping or granular

        pui::ArcKnobLNF lnf;
        const juce::Colour bg { pui::bg0 }, surface { pui::panelHi }, text { pui::text };
        const juce::Colour dim { pui::dim };
        const juce::Colour accent { pui::accent };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SamplerEditor)
    };

    juce::AudioProcessorEditor* SamplerProcessor::createEditor()
    {
        return new SamplerEditor (*this);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_PARTICLE_BUILD)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::SamplerProcessor();
}
#endif
