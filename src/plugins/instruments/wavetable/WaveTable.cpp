#include "WaveTable.h"
#include "core/ParameterId.h"
#include "WaveTableEditor.h"
#include "dsp/Waveshaper.h"   // softLimit output protection

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // ── Voice ────────────────────────────────────────────────────────────────
    void WaveTableVoice::renderNextBlock (juce::AudioBuffer<float>& out, int start, int num)
    {
        if (! ampEnv.isActive() || params.table == nullptr)
        {
            live.position[liveIndex].store (-1.0f, std::memory_order_relaxed);
            return;
        }

        ampEnv.setParameters (params.ampEnv);
        filterEnv.setParameters (params.filterEnv);

        const double sr = getSampleRate() > 0.0 ? getSampleRate() : 44100.0;
        const int    uni = juce::jlimit (1, maxUnison, params.unison);

        // Per-block unison setup: symmetric detune spread + equal-power pans.
        float panL[maxUnison], panR[maxUnison];
        for (int k = 0; k < uni; ++k)
        {
            const float spread = uni > 1 ? ((float) k / (float) (uni - 1)) * 2.0f - 1.0f : 0.0f;
            const float pan    = spread * params.width;                       // -1..1
            const float a      = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
            panL[k] = std::cos (a); panR[k] = std::sin (a);
            oscs[(size_t) k].setTable (params.table);
        }
        const float uniGain = 1.0f / std::sqrt ((float) uni);   // keep loudness flat

        // Glide: exponential slew toward the target pitch.
        const float glideCoef = params.glideSec > 1.0e-3f
            ? std::exp (-1.0f / ((float) sr * params.glideSec)) : 0.0f;

        const double lfoInc = params.lfoRateHz / sr;
        const double lfo2Inc = params.lfo2RateHz / sr;
        const bool   lfoToPos    = params.lfoTarget == 0;
        const bool   lfoToCutoff = params.lfoTarget == 1;
        const float bendSemitones = expression.pitchBendSemitones();

        const bool stereo = out.getNumChannels() > 1;
        auto* outL = out.getWritePointer (0);
        auto* outR = stereo ? out.getWritePointer (1) : outL;
        const bool driveActive = params.drive > 1.0e-4f;
        if (! driveActive && driveWasActive)
        {
            driveSatL.reset();
            driveSatR.reset();
            driveWasActive = false;
        }

        // For the display only: the last morph position this voice read.
        float shownPosition = live.position[liveIndex].load (std::memory_order_relaxed);

        for (int n = start; n < start + num; ++n)
        {
            currentHz = glideCoef > 0.0f
                ? targetHz + (currentHz - targetHz) * glideCoef : targetHz;

            const float lfo1Raw = dsp::lfoValueBipolar (params.lfoShape, lfoCycles);
            const float lfo2Raw = dsp::lfoValueBipolar (params.lfo2Shape, lfo2Cycles);
            const float lfo = params.lfoDepth * lfo1Raw;
            lfoCycles += lfoInc;
            lfo2Cycles += lfo2Inc;

            const float fEnv = filterEnv.getNextSample();
            const float aEnv = ampEnv.getNextSample();
            const auto mod = dsp::evaluateModMatrix (params.modSlots, lfo1Raw, lfo2Raw,
                                                      fEnv, aEnv, level,
                                                      expression.modWheel(), expression.pressure(),
                                                      expression.timbre());
            const float pos = juce::jlimit (0.0f, 1.0f,
                params.position + (lfoToPos ? lfo * 0.5f : 0.0f) + mod.timbre);
            shownPosition = pos;
            float cutoff = params.cutoff * std::pow (2.0f, fEnv * params.filterEnvAmt * 4.0f
                                                     + (lfoToCutoff ? lfo * 3.0f : 0.0f)
                                                     + mod.cutoffOctaves);
            cutoff = juce::jlimit (20.0f, (float) sr * 0.45f, cutoff);
            const float reso = juce::jlimit (0.0f, 1.0f, params.resonance + mod.resonance);
            filterL.setParams (cutoff, reso);
            if (stereo)
                filterR.setParams (cutoff, reso);

            // Unison stack -> stereo pre-filter mix (both stereo channels are
            // filtered independently so wide unison stacks never leak dry side).
            float sumL = 0.0f, sumR = 0.0f;
            for (int k = 0; k < uni; ++k)
            {
                const float cents = uni > 1
                    ? params.detuneCents * (((float) k / (float) (uni - 1)) * 2.0f - 1.0f) : 0.0f;
                oscs[(size_t) k].setFrequency (currentHz
                    * std::pow (2.0f, (cents / 100.0f + bendSemitones
                                      + mod.pitchSemitones) / 12.0f));
                const float s = oscs[(size_t) k].next (pos) * uniGain;
                sumL += s * panL[k];
                sumR += s * panR[k];
            }

            if (params.subLevel > 1.0e-4f)
            {
                subOsc.setFrequency (currentHz * 0.5f * std::pow (2.0f, (bendSemitones + mod.pitchSemitones) / 12.0f));
                const float subSample = subOsc.next (dsp::Oscillator::Wave::sine) * params.subLevel * 0.75f;
                sumL += subSample;
                sumR += subSample;
            }

            if (driveActive)
            {
                const float drvGain = 1.0f + params.drive * 3.8f;
                const float outScale = (1.0f + 0.35f * params.drive) / drvGain;
                sumL = driveSatL.process (sumL, drvGain, outScale);
                if (stereo)
                    sumR = driveSatR.process (sumR, drvGain, outScale);
                driveWasActive = true;
            }

            const float g = aEnv * level * params.level
                          * juce::jlimit (0.0f, 2.0f, 1.0f + mod.level);

            if (stereo)
            {
                const float filtL = filterL.process (sumL, params.filterType);
                const float filtR = filterR.process (sumR, params.filterType);
                outL[n] += dsp::softLimit (filtL * g);
                outR[n] += dsp::softLimit (filtR * g);
            }
            else
            {
                const float mono = 0.5f * (sumL + sumR);
                const float filt = filterL.process (mono, params.filterType);
                outL[n] += dsp::softLimit (filt * g);
            }

            if (! ampEnv.isActive())
            {
                clearCurrentNote();
                shownPosition = -1.0f;
                break;
            }
        }
        live.position[liveIndex].store (shownPosition, std::memory_order_relaxed);
    }

    // ── Parameters ───────────────────────────────────────────────────────────
    APVTS::ParameterLayout WaveTableProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;

        StringArray tableNames;
        for (const auto& t : dsp::factoryWavetables())
            tableNames.add (t.name);

        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "table", 1 }, "Table", tableNames, 0));
        // Keep the original five-choice range stable: adding User to `table`
        // would make old normalized host automation select the wrong sound.
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "usertable", 1 },
                   "Use User Table", false));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "position", 1 }, "Position",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));

        l.add (std::make_unique<AudioParameterInt>    (ParameterID { "unison", 1 }, "Unison", 1, 7, 1));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "detune", 1 }, "Detune",
                   NormalisableRange<float> (0.0f, 100.0f, 0.1f), 12.0f));           // cents
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "width", 1 }, "Width",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.6f));

        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "ftype", 1 }, "Filter",
                   StringArray { "Lowpass", "Highpass", "Bandpass" }, 0));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "cutoff", 1 }, "Cutoff",
                   NormalisableRange<float> (20.0f, 18000.0f, 1.0f, 0.3f), 9000.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "reso", 1 }, "Resonance",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.2f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "fenvamt", 1 }, "Filter Envelope Amount",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.4f));

        auto adsr = [&l] (const char* id, const char* name, float def, float maxV)
        {
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
                       NormalisableRange<float> (0.0f, maxV, 0.001f, 0.4f), def));
        };
        adsr ("fatt", "Filter Attack", 0.005f, 4.0f);
        adsr ("fdec", "Filter Decay",  0.25f,  4.0f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fsus", 1 }, "Filter Sustain",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        adsr ("frel", "Filter Release", 0.25f, 4.0f);
        adsr ("aatt", "Attack",  0.005f, 4.0f);
        adsr ("adec", "Decay",   0.15f,  4.0f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "asus", 1 }, "Sustain",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.8f));
        adsr ("arel", "Release", 0.25f,  4.0f);

        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfoshape", 1 }, "LFO Shape",
                   StringArray { "Sine", "Triangle", "Saw", "Square", "Random" }, 0));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "lforate", 1 }, "LFO Rate",
                   NormalisableRange<float> (0.02f, 20.0f, 0.01f, 0.4f), 1.0f));     // Hz
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "lfodepth", 1 }, "LFO Depth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfotarget", 1 }, "LFO Target",
                   StringArray { "Position", "Cutoff" }, 0));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfo2shape", 1 }, "LFO 2 Shape",
                   StringArray { "Sine", "Triangle", "Saw", "Square", "Random" }, 1));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "lfo2rate", 1 }, "LFO 2 Rate",
                   NormalisableRange<float> (0.02f, 20.0f, 0.01f, 0.4f), 0.25f));

        // New sources are appended so old normalized choice automation keeps
        // selecting the same source indices.
        const StringArray modSources { "Off", "LFO 1", "LFO 2", "Filter Env", "Amp Env", "Velocity",
                                       "Mod Wheel", "Pressure", "Timbre (CC74)" };
        const StringArray modDestinations { "Pitch", "Cutoff", "Resonance", "Position", "Level" };
        for (int slot = 1; slot <= 4; ++slot)
        {
            const auto n = String (slot);
            l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mod" + n + "src", 1 },
                       "Modulation " + n + " Source", modSources, 0));
            l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mod" + n + "dst", 1 },
                       "Modulation " + n + " Destination", modDestinations, 0));
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { "mod" + n + "amt", 1 },
                       "Modulation " + n + " Amount", NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));
        }

        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "glide", 1 }, "Glide",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f, 0.5f), 0.0f));      // seconds
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.122f));
        // Appended after legacy parameters so saved projects & automation stay intact.
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "sublevel", 1 }, "Sub Oscillator",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "drive", 1 }, "Drive",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "chorus", 1 }, "Stereo Chorus",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        return l;
    }

    // ── Processor ────────────────────────────────────────────────────────────
    WaveTableProcessor::WaveTableProcessor()
        : PluginBase ("Dish Soap WaveTable", layout(), true)
    {
        formats.registerBasicFormats();
        params.table = &dsp::factoryWavetables()[0];
        for (int i = 0; i < WaveTableLive::numVoices; ++i)
            synth.addVoice (new WaveTableVoice (params, synth, uiLive, i));
        synth.addSound (new WaveTableSound());

        using P = std::pair<juce::String, float>;
        auto preset = [] (juce::String name, std::vector<P> v)
        {
            v.push_back ({ "lfo2shape", 1.0f });
            v.push_back ({ "lfo2rate", 0.25f });
            for (int slot = 1; slot <= 4; ++slot)
            {
                const auto n = juce::String (slot);
                v.push_back ({ "mod" + n + "src", 0.0f });
                v.push_back ({ "mod" + n + "dst", 0.0f });
                v.push_back ({ "mod" + n + "amt", 0.0f });
            }
            return FactoryPreset { std::move (name), std::move (v) };
        };
        auto route = [] (FactoryPreset p, int slot, int source, int destination, float amount)
        {
            const auto n = juce::String (juce::jlimit (1, 4, slot));
            for (const auto& replacement : std::vector<P> {
                     { "mod" + n + "src", (float) source },
                     { "mod" + n + "dst", (float) destination },
                     { "mod" + n + "amt", amount } })
                for (auto& value : p.values)
                    if (value.first == replacement.first)
                    {
                        value.second = replacement.second;
                        break;
                    }
            return p;
        };
        factoryPresets = {
            preset ("Init",           { { "table", 0 }, { "position", 0.0f }, { "unison", 1 }, { "lfodepth", 0.0f }, { "cutoff", 9000 }, { "level", 0.122f } }),
            preset ("Morph Bass",     { { "table", 0 }, { "position", 0.75f }, { "unison", 2 }, { "detune", 7 }, { "width", 0.2f }, { "ftype", 0 }, { "cutoff", 700 }, { "reso", 0.35f }, { "fenvamt", 0.55f }, { "fatt", 0.003f }, { "fdec", 0.18f }, { "fsus", 0.1f }, { "aatt", 0.003f }, { "adec", 0.2f }, { "asus", 0.7f }, { "arel", 0.12f }, { "lfodepth", 0.0f }, { "glide", 0.03f }, { "level", 0.35f } }),
            preset ("Growl Bass",     { { "table", 3 }, { "position", 0.4f }, { "unison", 3 }, { "detune", 10 }, { "width", 0.3f }, { "cutoff", 900 }, { "reso", 0.5f }, { "fenvamt", 0.3f }, { "lfoshape", 0 }, { "lforate", 4.5f }, { "lfodepth", 0.5f }, { "lfotarget", 0 }, { "asus", 0.8f }, { "level", 0.45f } }),
            preset ("Super Lead",     { { "table", 0 }, { "position", 0.66f }, { "unison", 7 }, { "detune", 22 }, { "width", 1.0f }, { "cutoff", 12000 }, { "reso", 0.1f }, { "fenvamt", 0.2f }, { "aatt", 0.01f }, { "asus", 0.85f }, { "arel", 0.3f }, { "lfodepth", 0.0f }, { "level", 0.35f } }),
            preset ("Vocal Lead",     { { "table", 2 }, { "position", 0.2f }, { "unison", 3 }, { "detune", 9 }, { "width", 0.5f }, { "cutoff", 9000 }, { "lfoshape", 0 }, { "lforate", 0.8f }, { "lfodepth", 0.6f }, { "lfotarget", 0 }, { "glide", 0.05f }, { "level", 0.4f } }),
            preset ("Glass Pad",      { { "table", 4 }, { "position", 0.15f }, { "unison", 5 }, { "detune", 14 }, { "width", 0.9f }, { "cutoff", 7000 }, { "aatt", 0.8f }, { "adec", 1.0f }, { "asus", 0.8f }, { "arel", 1.4f }, { "fatt", 1.2f }, { "fenvamt", 0.25f }, { "lfoshape", 1 }, { "lforate", 0.15f }, { "lfodepth", 0.35f }, { "lfotarget", 0 }, { "level", 0.35f } }),
            preset ("Choir Pad",      { { "table", 2 }, { "position", 0.6f }, { "unison", 6 }, { "detune", 16 }, { "width", 1.0f }, { "cutoff", 5000 }, { "aatt", 0.6f }, { "asus", 0.9f }, { "arel", 1.2f }, { "lfoshape", 0 }, { "lforate", 0.3f }, { "lfodepth", 0.4f }, { "lfotarget", 0 }, { "level", 0.35f } }),
            preset ("Evolving Pad",   { { "table", 1 }, { "position", 0.0f }, { "unison", 4 }, { "detune", 12 }, { "width", 0.8f }, { "cutoff", 6000 }, { "aatt", 1.2f }, { "arel", 1.8f }, { "lfoshape", 1 }, { "lforate", 0.08f }, { "lfodepth", 0.9f }, { "lfotarget", 0 }, { "level", 0.35f } }),
            preset ("Digital Pluck",  { { "table", 3 }, { "position", 0.1f }, { "unison", 2 }, { "detune", 6 }, { "width", 0.4f }, { "cutoff", 10000 }, { "fenvamt", 0.7f }, { "fatt", 0.001f }, { "fdec", 0.12f }, { "fsus", 0.0f }, { "aatt", 0.001f }, { "adec", 0.3f }, { "asus", 0.0f }, { "arel", 0.25f }, { "lfodepth", 0.0f }, { "level", 0.45f } }),
            preset ("Bell Keys",      { { "table", 4 }, { "position", 0.5f }, { "unison", 1 }, { "cutoff", 12000 }, { "aatt", 0.001f }, { "adec", 1.2f }, { "asus", 0.0f }, { "arel", 0.8f }, { "fenvamt", 0.1f }, { "lfodepth", 0.0f }, { "level", 0.4f } }),
            preset ("Organ Stack",    { { "table", 1 }, { "position", 0.55f }, { "unison", 2 }, { "detune", 4 }, { "width", 0.3f }, { "cutoff", 10000 }, { "aatt", 0.005f }, { "asus", 1.0f }, { "arel", 0.08f }, { "fenvamt", 0.0f }, { "lfodepth", 0.0f }, { "level", 0.4f } }),
            preset ("Formant Sweep",  { { "table", 2 }, { "position", 0.0f }, { "unison", 3 }, { "detune", 8 }, { "width", 0.6f }, { "cutoff", 9000 }, { "lfoshape", 2 }, { "lforate", 0.25f }, { "lfodepth", 1.0f }, { "lfotarget", 0 }, { "asus", 0.85f }, { "level", 0.38f } }),
            preset ("Wobble",         { { "table", 3 }, { "position", 0.65f }, { "unison", 3 }, { "detune", 12 }, { "width", 0.5f }, { "ftype", 0 }, { "cutoff", 2500 }, { "reso", 0.55f }, { "lfoshape", 0 }, { "lforate", 2.0f }, { "lfodepth", 0.8f }, { "lfotarget", 1 }, { "asus", 0.9f }, { "level", 0.4f } }),
            preset ("Air Keys",       { { "table", 0 }, { "position", 0.15f }, { "unison", 2 }, { "detune", 5 }, { "width", 0.5f }, { "cutoff", 14000 }, { "aatt", 0.01f }, { "adec", 0.5f }, { "asus", 0.5f }, { "arel", 0.5f }, { "fenvamt", 0.15f }, { "lfodepth", 0.0f }, { "level", 0.4f } }),
            route (route (preset ("Matrix Motion", { { "table", 3 }, { "position", 0.35f }, { "unison", 4 }, { "detune", 13 }, { "width", 0.75f }, { "cutoff", 2400 }, { "reso", 0.35f }, { "lfodepth", 0.0f }, { "asus", 0.85f }, { "level", 0.36f } }),
                          1, 1, 3, 0.8f), 2, 2, 1, 0.35f),
            route (route (preset ("Velocity Glass", { { "table", 4 }, { "position", 0.15f }, { "unison", 3 }, { "detune", 8 }, { "width", 0.55f }, { "cutoff", 8000 }, { "reso", 0.2f }, { "fenvamt", 0.4f }, { "aatt", 0.002f }, { "adec", 0.7f }, { "asus", 0.2f }, { "arel", 0.8f }, { "lfodepth", 0.0f }, { "level", 0.38f } }),
                          1, 5, 3, 0.7f), 2, 3, 2, 0.35f),
            // -- Curated production roles --
            route (preset ("Bass: Sub Pulse", { { "table", 1 }, { "position", 0.18f }, { "unison", 1 }, { "cutoff", 520 }, { "reso", 0.18f }, { "fenvamt", 0.48f }, { "fatt", 0.002f }, { "fdec", 0.22f }, { "fsus", 0.18f }, { "aatt", 0.002f }, { "asus", 0.92f }, { "arel", 0.12f }, { "glide", 0.11f }, { "level", 0.31f } }),
                   1, 5, 1, 0.28f),
            route (route (preset ("Bass: Talking Reese", { { "table", 2 }, { "position", 0.35f }, { "unison", 4 }, { "detune", 24 }, { "width", 0.62f }, { "cutoff", 1050 }, { "reso", 0.38f }, { "asus", 0.9f }, { "arel", 0.16f }, { "lfodepth", 0.0f }, { "glide", 0.04f }, { "level", 0.37f } }),
                          1, 1, 3, 0.62f), 2, 2, 1, 0.38f),
            route (route (preset ("Lead: Modern Mono", { { "table", 0 }, { "position", 0.58f }, { "unison", 3 }, { "detune", 8 }, { "width", 0.45f }, { "cutoff", 7200 }, { "reso", 0.14f }, { "fenvamt", 0.32f }, { "aatt", 0.004f }, { "asus", 0.9f }, { "arel", 0.22f }, { "glide", 0.075f }, { "level", 0.26f } }),
                          1, 5, 1, 0.42f), 2, 1, 0, 0.025f),
            route (route (preset ("Pad: Frozen Motion", { { "table", 4 }, { "position", 0.72f }, { "unison", 6 }, { "detune", 18 }, { "width", 1.0f }, { "ftype", 1 }, { "cutoff", 420 }, { "reso", 0.20f }, { "aatt", 1.4f }, { "adec", 1.1f }, { "asus", 0.88f }, { "arel", 2.2f }, { "lfodepth", 0.0f }, { "level", 0.30f } }),
                          1, 2, 3, 0.52f), 2, 1, 1, 0.22f),
            route (route (preset ("Keys: Digital EP", { { "table", 4 }, { "position", 0.32f }, { "unison", 2 }, { "detune", 4 }, { "width", 0.32f }, { "cutoff", 6800 }, { "reso", 0.12f }, { "fenvamt", 0.30f }, { "fatt", 0.002f }, { "fdec", 0.5f }, { "fsus", 0.12f }, { "aatt", 0.002f }, { "adec", 0.85f }, { "asus", 0.28f }, { "arel", 0.65f }, { "level", 0.40f } }),
                          1, 5, 3, 0.40f), 2, 5, 4, 0.22f),
            route (route (preset ("Rhythmic: Pulse Motion", { { "table", 3 }, { "position", 0.25f }, { "unison", 3 }, { "detune", 10 }, { "width", 0.68f }, { "cutoff", 2800 }, { "reso", 0.28f }, { "aatt", 0.01f }, { "asus", 0.82f }, { "arel", 0.28f }, { "lfoshape", 3 }, { "lforate", 4.0f }, { "lfodepth", 0.72f }, { "lfotarget", 1 }, { "level", 0.36f } }),
                          1, 2, 3, 0.32f), 2, 5, 1, 0.25f),
            // -- Modern sub, drive & stereo chorus presets (appended after legacy 0..21) --
            preset ("Modern: Wide Supersaw", { { "table", 0 }, { "position", 0.66f }, { "unison", 7 }, { "detune", 20 }, { "width", 1.0f }, { "cutoff", 10500 }, { "reso", 0.12f }, { "fenvamt", 0.26f }, { "aatt", 0.008f }, { "asus", 0.86f }, { "arel", 0.38f }, { "sublevel", 0.32f }, { "drive", 0.28f }, { "chorus", 0.45f }, { "level", 0.32f } }),
            route (preset ("Modern: Lush Shimmer Pad", { { "table", 4 }, { "position", 0.22f }, { "unison", 5 }, { "detune", 16 }, { "width", 0.95f }, { "cutoff", 5200 }, { "reso", 0.18f }, { "fenvamt", 0.30f }, { "fatt", 0.9f }, { "aatt", 0.95f }, { "adec", 1.1f }, { "asus", 0.85f }, { "arel", 1.8f }, { "lfoshape", 1 }, { "lforate", 0.14f }, { "lfodepth", 0.35f }, { "lfotarget", 0 }, { "sublevel", 0.15f }, { "drive", 0.14f }, { "chorus", 0.68f }, { "level", 0.30f } }),
                   1, 2, 1, 0.22f),
            route (preset ("Modern: Deep Sub Bass", { { "table", 1 }, { "position", 0.26f }, { "unison", 2 }, { "detune", 5 }, { "width", 0.15f }, { "cutoff", 580 }, { "reso", 0.22f }, { "fenvamt", 0.56f }, { "fatt", 0.002f }, { "fdec", 0.19f }, { "fsus", 0.14f }, { "aatt", 0.002f }, { "asus", 0.90f }, { "arel", 0.12f }, { "glide", 0.045f }, { "sublevel", 0.78f }, { "drive", 0.44f }, { "chorus", 0.0f }, { "level", 0.34f } }),
                   1, 5, 1, 0.25f),
            route (preset ("Modern: Velvet Keys", { { "table", 1 }, { "position", 0.34f }, { "unison", 3 }, { "detune", 7 }, { "width", 0.48f }, { "cutoff", 4400 }, { "reso", 0.14f }, { "fenvamt", 0.38f }, { "fatt", 0.003f }, { "fdec", 0.48f }, { "fsus", 0.20f }, { "aatt", 0.004f }, { "adec", 0.85f }, { "asus", 0.36f }, { "arel", 0.65f }, { "sublevel", 0.12f }, { "drive", 0.22f }, { "chorus", 0.46f }, { "level", 0.36f } }),
                   1, 5, 3, 0.32f),
            route (preset ("Modern: Cyber Pluck", { { "table", 3 }, { "position", 0.18f }, { "unison", 3 }, { "detune", 9 }, { "width", 0.58f }, { "cutoff", 3200 }, { "reso", 0.28f }, { "fenvamt", 0.72f }, { "fatt", 0.001f }, { "fdec", 0.14f }, { "fsus", 0.04f }, { "aatt", 0.001f }, { "adec", 0.28f }, { "asus", 0.08f }, { "arel", 0.26f }, { "sublevel", 0.18f }, { "drive", 0.34f }, { "chorus", 0.50f }, { "level", 0.38f } }),
                   1, 5, 1, 0.36f),
        };

        // Append expression to unused matrix slots so controller-neutral
        // recall remains bit-for-bit compatible with the existing bank.
        factoryPresets[4]  = route (factoryPresets[4],  1, 6, 3, 0.42f); // Vocal Lead, wheel -> position
        factoryPresets[4]  = route (factoryPresets[4],  2, 7, 1, 0.28f); // pressure -> cutoff
        factoryPresets[4]  = route (factoryPresets[4],  3, 8, 3, 0.36f); // CC74 -> position
        factoryPresets[18] = route (factoryPresets[18], 3, 6, 1, 0.36f); // Lead: Modern Mono, wheel -> cutoff
        factoryPresets[18] = route (factoryPresets[18], 4, 7, 4, 0.22f); // pressure -> level
        factoryPresets[20] = route (factoryPresets[20], 3, 7, 1, 0.26f); // Keys: Digital EP, pressure -> cutoff
        factoryPresets[20] = route (factoryPresets[20], 4, 8, 3, 0.24f); // CC74 -> position
        jassert (factoryPresets.size() == 27);
        jassert (validateFactoryPrograms().wasOk());
    }

    void WaveTableProcessor::prepareToPlay (double sampleRate, int)
    {
        synth.setCurrentPlaybackSampleRate (sampleRate);
        stereoChorus.prepare (sampleRate);
        pullParams();
    }

    void WaveTableProcessor::pullParams()
    {
        auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };

        const auto& tables = dsp::factoryWavetables();
        const int tableIdx = juce::jlimit (0, (int) tables.size() - 1, (int) get ("table"));
        const bool useUser = get ("usertable") >= 0.5f;
        if (useUser)
        {
            audioUserTable = std::atomic_load_explicit (&userTable, std::memory_order_acquire);
            params.table = audioUserTable != nullptr ? &audioUserTable->table
                                                     : &tables[(size_t) tableIdx];
        }
        else
        {
            params.table = &tables[(size_t) tableIdx];
            audioUserTable.reset();
        }
        params.position = get ("position");

        params.unison      = (int) get ("unison");
        params.detuneCents = get ("detune");
        params.width       = get ("width");

        params.filterType   = (int) get ("ftype");
        params.cutoff       = get ("cutoff");
        params.resonance    = get ("reso");
        params.filterEnvAmt = get ("fenvamt");

        params.filterEnv = { get ("fatt"), get ("fdec"), get ("fsus"), get ("frel") };
        params.ampEnv    = { get ("aatt"), get ("adec"), get ("asus"), get ("arel") };

        params.lfoShape  = static_cast<dsp::LfoShape> ((int) get ("lfoshape"));
        params.lfoRateHz = get ("lforate");
        params.lfoDepth  = get ("lfodepth");
        params.lfoTarget = (int) get ("lfotarget");
        params.lfo2Shape = static_cast<dsp::LfoShape> ((int) get ("lfo2shape"));
        params.lfo2RateHz = get ("lfo2rate");
        for (int slot = 0; slot < 4; ++slot)
        {
            const int n = slot + 1;   // a juce::String id would allocate on the audio thread
            params.modSlots[(size_t) slot].source = (dsp::ModSource) (int) get (ParameterId ("mod", n, "src"));
            params.modSlots[(size_t) slot].destination = (dsp::ModDestination) (int) get (ParameterId ("mod", n, "dst"));
            params.modSlots[(size_t) slot].amount = get (ParameterId ("mod", n, "amt"));
        }

        params.glideSec = get ("glide");
        params.level    = get ("level");
        params.subLevel = get ("sublevel");
        params.drive    = get ("drive");
        params.chorus   = get ("chorus");

        uiTableIndex.store (useUser && audioUserTable != nullptr
                                ? userTableChoiceIndex() : tableIdx);
    }

    juce::Result WaveTableProcessor::loadUserWavetable (
        const juce::File& file, dsp::WavetableImportMode mode)
    {
        const auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr || loaded.buffer->getNumSamples() < 32)
            return juce::Result::fail ("The selected file does not contain enough readable audio.");
        if (loaded.buffer->getNumSamples() > 12000000)
            return juce::Result::fail ("Please choose a wavetable or audio file shorter than about four minutes.");

        auto imported = dsp::importWavetable (*loaded.buffer, loaded.name, mode);
        if (imported == nullptr)
            return juce::Result::fail ("Dish Soap could not derive stable wavetable cycles from this file.");

        std::shared_ptr<const dsp::ImportedWavetable> immutable = std::move (imported);
        std::atomic_store_explicit (&userTable, immutable, std::memory_order_release);
        if (auto* parameter = apvts.getParameter ("usertable"))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (1.0f);
            parameter->endChangeGesture();
        }
        uiTableIndex.store (userTableChoiceIndex());
        return juce::Result::ok();
    }

    void WaveTableProcessor::clearUserWavetable()
    {
        std::atomic_store_explicit (&userTable,
            std::shared_ptr<const dsp::ImportedWavetable> {}, std::memory_order_release);
        if (auto* parameter = apvts.getParameter ("usertable"))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (0.0f);
            parameter->endChangeGesture();
        }
        uiTableIndex.store ((int) apvts.getRawParameterValue ("table")->load());
    }

    const dsp::Wavetable* WaveTableProcessor::tableForEditor (
        std::shared_ptr<const dsp::ImportedWavetable>& heldUser) const
    {
        const auto& tables = dsp::factoryWavetables();
        const int selected = uiTableIndex.load (std::memory_order_relaxed);
        if (selected == (int) tables.size())
        {
            heldUser = userWavetableSnapshot();
            if (heldUser != nullptr) return &heldUser->table;
        }
        return &tables[(size_t) juce::jlimit (0, (int) tables.size() - 1, selected)];
    }

    void WaveTableProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        juce::XmlElement root ("DishSoapWaveTable");
        root.setAttribute ("version", 2);
        if (auto paramsXml = createParameterStateXml())
            root.addChildElement (new juce::XmlElement (*paramsXml));

        if (const auto user = userWavetableSnapshot())
        {
            auto* element = root.createNewChildElement ("UserTable");
            element->setAttribute ("name", user->table.name);
            element->setAttribute ("sourceFrames", user->sourceFrameCount);
            element->setAttribute ("sourceFrameLength", user->sourceFrameLength);
            element->setAttribute ("mode", (int) user->mode);
            element->addTextElement (encodeAudioBase64 (user->normalizedFrames, 44100.0));
        }
        copyXmlToBinary (root, destination);
    }

    void WaveTableProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr) return;

        // v1 was PluginBase's bare PARAMS tree. v2 wraps it so a normalized
        // user table can travel with projects and .dishsoappreset files.
        if (xml->hasTagName ("PARAMS"))
        {
            if (! restoreParameterStateXml (*xml)) return;
        }
        else if (auto* paramsXml = xml->getChildByName ("PARAMS"))
        {
            if (! restoreParameterStateXml (*paramsXml)) return;
        }

        std::shared_ptr<const dsp::ImportedWavetable> restored;
        if (auto* element = xml->getChildByName ("UserTable"))
        {
            const auto decoded = decodeAudioBase64 (formats, element->getAllSubText());
            if (decoded.buffer != nullptr)
            {
                auto imported = dsp::importWavetable (*decoded.buffer,
                    element->getStringAttribute ("name", "User Table"),
                    dsp::WavetableImportMode::frameStrip);
                if (imported != nullptr)
                {
                    imported->sourceFrameCount = element->getIntAttribute (
                        "sourceFrames", imported->sourceFrameCount);
                    imported->sourceFrameLength = element->getIntAttribute (
                        "sourceFrameLength", imported->sourceFrameLength);
                    imported->mode = (dsp::WavetableImportMode) juce::jlimit (0, 2,
                        element->getIntAttribute ("mode", 0));
                    restored = std::move (imported);
                }
            }
        }
        std::atomic_store_explicit (&userTable, restored, std::memory_order_release);

        if (restored == nullptr && apvts.getRawParameterValue ("usertable")->load() >= 0.5f)
            if (auto* parameter = apvts.getParameter ("usertable"))
                parameter->setValueNotifyingHost (0.0f);

        const int factoryIndex = juce::jlimit (0, userTableChoiceIndex() - 1,
            (int) apvts.getRawParameterValue ("table")->load());
        const bool useRestored = restored != nullptr
            && apvts.getRawParameterValue ("usertable")->load() >= 0.5f;
        uiTableIndex.store (useRestored ? userTableChoiceIndex() : factoryIndex);
    }

    void WaveTableProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();
        pullParams();

        synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());
        midi.clear();

        if (buffer.getNumChannels() >= 2)
        {
            auto* l = buffer.getWritePointer (0);
            auto* r = buffer.getWritePointer (1);
            for (int n = 0; n < buffer.getNumSamples(); ++n)
            {
                stereoChorus.process (l[n], r[n], params.chorus);
                l[n] = dsp::softLimit (l[n]);
                r[n] = dsp::softLimit (r[n]);
            }
        }

        // For the display: the position the newest sounding voice really read
        // (its LFO and modulation routes included), or the dial's when silent.
        float shown = -1.0f;
        const int newest = uiLive.newest.load (std::memory_order_relaxed);
        if (newest >= 0 && newest < WaveTableLive::numVoices)
            shown = uiLive.position[(size_t) newest].load (std::memory_order_relaxed);
        for (size_t voice = 0; shown < 0.0f && voice < uiLive.position.size(); ++voice)
            shown = uiLive.position[voice].load (std::memory_order_relaxed);
        uiPosition.store (shown >= 0.0f ? shown : params.position, std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* WaveTableProcessor::createEditor()
    {
        return new WaveTableEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::WaveTableProcessor();
}
#endif
