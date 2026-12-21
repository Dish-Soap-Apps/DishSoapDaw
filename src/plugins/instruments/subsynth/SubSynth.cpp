#include "SubSynth.h"
#include "core/ParameterId.h"
#include "SubSynthEditor.h"
#include "dsp/Waveshaper.h"   // softLimit output protection

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // ── Voice ───────────────────────────────────────────────────────────────────
    void SubSynthVoice::renderNextBlock (juce::AudioBuffer<float>& out, int start, int num)
    {
        if (! ampEnv.isActive())
            return;

        // Live-editable per-block setup.
        ampEnv.setParameters (params.ampEnv);
        filterEnv.setParameters (params.filterEnv);
        const float detuneRatio = std::pow (2.0f, params.detuneCents / 1200.0f);
        const bool modulationActive = dsp::activeModRoutes (params.modSlots) > 0;
        const float bendSemitones = expression.pitchBendSemitones();
        const float bendRatio = std::pow (2.0f, bendSemitones / 12.0f);
        const double sr = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
        const double lfoInc1 = (double) params.lfoRateHz[0] / sr;
        const double lfoInc2 = (double) params.lfoRateHz[1] / sr;
        const bool driftActive = params.drift > 1.0e-4f;
        const bool driveActive = params.drive > 1.0e-4f;
        if (! driveActive && driveWasActive)
        {
            driveSat.reset();
            driveWasActive = false;
        }
        const double driftInc = (0.19 + 0.043 * (double) (voiceIndex % 5)) / sr;
        const float voiceSign = (voiceIndex % 2 == 0) ? 1.0f : -1.0f;
        const float voiceSpread = voiceSign * (0.35f + 0.16f * (float) (voiceIndex / 2));
        const float staticDriftCents = driftActive ? voiceSpread * 4.5f * params.drift : 0.0f;
        const float cutoffDriftMult  = driftActive ? 1.0f + voiceSpread * 0.055f * params.drift : 1.0f;
        const bool stereoOut = out.getNumChannels() > 1;
        const float pan = (stereoOut && driftActive) ? voiceSpread * 0.28f * params.drift : 0.0f;
        const float panGainL = (stereoOut && driftActive) ? std::cos ((pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi) * 1.41421356f : 1.0f;
        const float panGainR = (stereoOut && driftActive) ? std::sin ((pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi) * 1.41421356f : 1.0f;

        // Glide: a one-pole slew toward the target pitch. Off (or already
        // there) means the frequency is set once for the block, exactly as
        // before - the per-sample path only runs when it has to.
        const bool gliding = params.glideMs > 1.0f
                          && std::abs (currentHz - noteHz) > 0.01f;
        const float glideCoeff = gliding
            ? 1.0f - std::exp (-1.0f / (params.glideMs * 0.001f * (float) sr))
            : 1.0f;
        if (! gliding && ! driftActive)
        {
            currentHz = noteHz;
            osc1.setFrequency (currentHz * bendRatio);
            osc2.setFrequency (currentHz * bendRatio * detuneRatio);
            subOsc.setFrequency (currentHz * bendRatio * 0.5f);
        }

        for (int n = start; n < start + num; ++n)
        {
            if (gliding)
                currentHz += (noteHz - currentHz) * glideCoeff;
            else
                currentHz = noteHz;

            float driftCents = 0.0f;
            if (driftActive)
            {
                driftCents = staticDriftCents
                    + (float) std::sin (juce::MathConstants<double>::twoPi * driftPhase) * 4.5f * params.drift;
                driftPhase += driftInc;
                if (driftPhase >= 1.0) driftPhase -= 1.0;
            }

            if ((gliding || driftActive) && ! modulationActive)
            {
                const float hz = currentHz * bendRatio * std::pow (2.0f, driftCents / 1200.0f);
                osc1.setFrequency (hz);
                osc2.setFrequency (hz * detuneRatio);
                subOsc.setFrequency (hz * 0.5f);
            }

            const float fEnv = filterEnv.getNextSample();
            const float aEnv = ampEnv.getNextSample();

            float lfo1 = 0.0f, lfo2 = 0.0f;
            if (modulationActive)
            {
                lfo1 = dsp::lfoValueBipolar (params.lfoShape[0], lfoCycles[0]);
                lfo2 = dsp::lfoValueBipolar (params.lfoShape[1], lfoCycles[1]);
                lfoCycles[0] += lfoInc1;
                lfoCycles[1] += lfoInc2;
            }
            const auto mod = dsp::evaluateModMatrix (params.modSlots, lfo1, lfo2,
                                                      fEnv, aEnv, level,
                                                      expression.modWheel(), expression.pressure(),
                                                      expression.timbre());

            if (modulationActive)
            {
                const float modHz = currentHz * std::pow (
                    2.0f, (bendSemitones + mod.pitchSemitones + driftCents * 0.01f) / 12.0f);
                osc1.setFrequency (modHz);
                osc2.setFrequency (modHz * detuneRatio);
                subOsc.setFrequency (modHz * 0.5f);
            }

            // Filter env opens the cutoff by up to filterEnvAmt octaves.
            const float cutoff = params.cutoff * cutoffDriftMult * std::pow (2.0f,
                fEnv * params.filterEnvAmt * 4.0f + mod.cutoffOctaves);
            filter.setParams (cutoff,
                juce::jlimit (0.0f, 1.0f, params.resonance + mod.resonance));

            const float o1 = osc1.next (params.osc1Wave);
            const float o2 = osc2.next (params.osc2Wave);
            const float oscMix = juce::jlimit (0.0f, 1.0f, params.oscMix + mod.timbre);
            float mixed = o1 * (1.0f - oscMix) + o2 * oscMix;

            // Sub and noise are ADDED rather than mixed in: they are there to
            // fill out what the oscillators already do, and crossfading them
            // against it would mean turning the patch down to add weight.
            if (params.subLevel > 0.0f)
                mixed += subOsc.next (dsp::Oscillator::Wave::square) * params.subLevel;
            if (params.noiseLevel > 0.0f)
                mixed += (rng.nextFloat() * 2.0f - 1.0f) * params.noiseLevel;

            if (driveActive)
            {
                const float drvGain = 1.0f + params.drive * 3.8f;
                const float outScale = (1.0f + 0.35f * params.drive) / drvGain;
                mixed = driveSat.process (mixed, drvGain, outScale);
                driveWasActive = true;
            }

            const float modLevel = juce::jlimit (0.0f, 2.0f, 1.0f + mod.level);
            const float s = filter.processLowpass (mixed) * aEnv * level * params.level * modLevel;

            if (stereoOut)
            {
                out.addSample (0, n, s * panGainL);
                out.addSample (1, n, s * panGainR);
                for (int ch = 2; ch < out.getNumChannels(); ++ch)
                    out.addSample (ch, n, s);
            }
            else
            {
                out.addSample (0, n, s);
            }

            if (! ampEnv.isActive())
            {
                clearCurrentNote();
                break;
            }
        }
    }

    // ── Processor ───────────────────────────────────────────────────────────────
    APVTS::ParameterLayout SubSynthProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        const StringArray waves { "Saw", "Square", "Triangle", "Sine" };

        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "osc1", 1 }, "Oscillator 1", waves, 0));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "osc2", 1 }, "Oscillator 2", waves, 0));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "detune", 1 }, "Detune",
                   NormalisableRange<float> (-50.0f, 50.0f, 0.1f), 8.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "oscmix", 1 }, "Oscillator Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));

        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "cutoff", 1 }, "Cutoff",
                   NormalisableRange<float> (20.0f, 18000.0f, 1.0f, 0.3f), 6000.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "reso", 1 }, "Resonance",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.2f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "fenvamt", 1 }, "Filter Envelope Amount",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));

        auto adsr = [&l] (const char* id, const char* name, float def, float maxV, float skew)
        {
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
                       NormalisableRange<float> (0.0f, maxV, 0.001f, skew), def));
        };
        adsr ("fatt", "Filter Attack", 0.005f, 4.0f, 0.4f);
        adsr ("fdec", "Filter Decay",  0.2f,   4.0f, 0.4f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fsus", 1 }, "Filter Sustain",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        adsr ("frel", "Filter Release", 0.2f,  4.0f, 0.4f);

        adsr ("aatt", "Attack", 0.005f, 4.0f, 0.4f);
        adsr ("adec", "Decay",  0.1f,   4.0f, 0.4f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "asus", 1 }, "Sustain",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.8f));
        adsr ("arel", "Release", 0.2f,  4.0f, 0.4f);

        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "sublevel", 1 }, "Sub Oscillator",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "noise", 1 }, "Noise",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        {
            NormalisableRange<float> gr (0.0f, 1000.0f, 1.0f);
            gr.setSkewForCentre (120.0f);
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { "glide", 1 }, "Glide", gr, 0.0f));
        }
        const StringArray lfoShapes { "Sine", "Triangle", "Saw", "Square", "Random" };
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfo1shape", 1 }, "LFO 1 Shape", lfoShapes, 0));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "lfo1rate", 1 }, "LFO 1 Rate",
                   NormalisableRange<float> (0.02f, 20.0f, 0.01f, 0.4f), 1.0f));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "lfo2shape", 1 }, "LFO 2 Shape", lfoShapes, 1));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "lfo2rate", 1 }, "LFO 2 Rate",
                   NormalisableRange<float> (0.02f, 20.0f, 0.01f, 0.4f), 0.25f));

        // New sources are appended so old normalized choice automation keeps
        // selecting the same source indices.
        const StringArray modSources { "Off", "LFO 1", "LFO 2", "Filter Env", "Amp Env", "Velocity",
                                       "Mod Wheel", "Pressure", "Timbre (CC74)" };
        const StringArray modDestinations { "Pitch", "Cutoff", "Resonance", "Osc Mix", "Level" };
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
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.083f));
        // Appended after legacy parameters so saved projects & automation stay intact.
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "drift", 1 }, "Analog Drift",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "chorus", 1 }, "Stereo Chorus",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        return l;
    }

    SubSynthProcessor::SubSynthProcessor()
        : PluginBase ("Dish Soap SubSynth", layout(), true)
    {
        synth.addSound (new SubSynthSound());
        for (int i = 0; i < 8; ++i)
            synth.addVoice (new SubSynthVoice (params, shared, synth, i));

        // Core voice parameters are explicit so the bank is easy to audition
        // and review; PluginBase also resets every omitted parameter first.
        // Waves: 0 = Saw, 1 = Square, 2 = Triangle, 3 = Sine.
        auto preset = [] (const char* name, float o1, float o2, float det, float mix,
                          float cut, float res, float fenv,
                          float fa, float fd, float fs, float fr,
                          float aa, float ad, float as, float ar, float lvl)
        {
            PluginBase::FactoryPreset p { name, {
                { "osc1", o1 }, { "osc2", o2 }, { "detune", det }, { "oscmix", mix },
                { "cutoff", cut }, { "reso", res }, { "fenvamt", fenv },
                { "fatt", fa }, { "fdec", fd }, { "fsus", fs }, { "frel", fr },
                { "aatt", aa }, { "adec", ad }, { "asus", as }, { "arel", ar },
                { "lfo1shape", 0.0f }, { "lfo1rate", 1.0f },
                { "lfo2shape", 1.0f }, { "lfo2rate", 0.25f },
                { "level", lvl } } };
            for (int slot = 1; slot <= 4; ++slot)
            {
                const auto n = juce::String (slot);
                p.values.push_back ({ "mod" + n + "src", 0.0f });
                p.values.push_back ({ "mod" + n + "dst", 0.0f });
                p.values.push_back ({ "mod" + n + "amt", 0.0f });
            }
            return p;
        };

        // The presets above list every parameter, which is what stops a partial
        // preset inheriting stale values - but that also means they all carry
        // sub/noise/glide at zero, i.e. unchanged. These add the new controls.
        auto plus = [] (PluginBase::FactoryPreset p, float sub, float noise, float glide)
        {
            p.values.push_back ({ "sublevel", sub });
            p.values.push_back ({ "noise", noise });
            p.values.push_back ({ "glide", glide });
            return p;
        };
        auto analog = [] (PluginBase::FactoryPreset p, float drv, float drf, float cho)
        {
            p.values.push_back ({ "drive", drv });
            p.values.push_back ({ "drift", drf });
            p.values.push_back ({ "chorus", cho });
            return p;
        };
        auto route = [] (PluginBase::FactoryPreset p, int slot, int source,
                         int destination, float amount)
        {
            const auto n = juce::String (juce::jlimit (1, 4, slot));
            for (const auto& replacement : std::vector<std::pair<juce::String, float>> {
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
            //       name             o1 o2  det  mix    cut   res  fenv   fa     fd    fs    fr    aa     ad    as    ar    lvl
            plus (preset ("Init",     0, 0,  8,  0.5f, 6000,  0.2f, 0.5f, 0.005f,0.2f,0.3f,0.2f, 0.005f,0.1f,0.8f,0.2f, 0.083f), 0.0f, 0.0f, 0.0f),
            // ── Bass ──
            preset ("Bass: Fat",      0, 1,  6,  0.5f,  800,  0.35f,0.6f, 0.005f,0.25f,0.1f, 0.2f, 0.005f,0.2f, 0.8f, 0.1f, 0.50f),
            preset ("Bass: Sub",      3, 2,  0,  0.35f, 420,  0.05f,0.2f, 0.005f,0.3f, 0.5f, 0.2f, 0.005f,0.3f, 0.9f, 0.12f,0.55f),
            preset ("Bass: Acid",     0, 0,  0,  0.0f,  350,  0.78f,0.85f,0.002f,0.18f,0.0f, 0.15f,0.002f,0.25f,0.6f, 0.1f, 0.45f),
            preset ("Bass: Reese",    0, 0,  24, 0.5f,  600,  0.25f,0.3f, 0.01f, 0.3f, 0.4f, 0.2f, 0.005f,0.3f, 0.85f,0.2f, 0.45f),
            // ── Lead ──
            preset ("Lead: Bright",   0, 0,  12, 0.5f,  9000, 0.2f, 0.2f, 0.005f,0.2f, 0.5f, 0.3f, 0.005f,0.1f, 0.9f, 0.3f, 0.40f),
            preset ("Lead: Square",   1, 1,  7,  0.5f,  5000, 0.3f, 0.35f,0.005f,0.3f, 0.4f, 0.25f,0.005f,0.15f,0.85f,0.25f,0.40f),
            preset ("Lead: Saw Stack",0, 0,  18, 0.5f,  8000, 0.15f,0.25f,0.01f, 0.2f, 0.6f, 0.4f, 0.01f, 0.2f, 0.8f, 0.5f, 0.38f),
            // ── Pad ──
            preset ("Pad: Soft",      2, 0,  10, 0.5f,  3000, 0.1f, 0.4f, 0.5f,  0.4f, 0.6f, 1.0f, 0.6f,  0.3f, 0.85f,1.2f, 0.35f),
            preset ("Pad: Warm",      0, 0,  14, 0.5f,  2500, 0.12f,0.3f, 0.8f,  0.5f, 0.7f, 1.4f, 0.8f,  0.5f, 0.8f, 1.5f, 0.33f),
            preset ("Pad: Glass",     3, 2,  9,  0.5f,  6000, 0.15f,0.5f, 0.6f,  0.5f, 0.5f, 1.2f, 0.7f,  0.4f, 0.7f, 1.3f, 0.34f),
            // ── Synth / Keys ──
            preset ("Synth: Pluck",   0, 2,  4,  0.4f,  6000, 0.4f, 0.7f, 0.002f,0.15f,0.0f, 0.15f,0.002f,0.2f, 0.4f, 0.2f, 0.45f),
            preset ("Synth: Stab",    0, 1,  8,  0.5f,  4500, 0.35f,0.5f, 0.002f,0.18f,0.2f, 0.12f,0.002f,0.18f,0.5f, 0.12f,0.42f),
            preset ("Keys: Soft EP",  3, 2,  5,  0.45f, 4000, 0.1f, 0.4f, 0.005f,0.4f, 0.2f, 0.3f, 0.005f,0.35f,0.5f, 0.4f, 0.42f),
            preset ("Synth: Hollow",  1, 1,  0,  0.0f,  3500, 0.25f,0.4f, 0.01f, 0.25f,0.4f, 0.3f, 0.01f, 0.2f, 0.7f, 0.3f, 0.40f),
            // -- New: sub-oscillator, noise and glide --
            plus (preset ("Bass: Sub Weight", 0, 0, 0,  0.0f,  500,  0.20f,0.4f, 0.005f,0.25f,0.3f, 0.2f, 0.005f,0.2f, 0.9f, 0.12f,0.45f), 0.6f, 0.0f, 0.0f),
            plus (preset ("Lead: Portamento", 0, 1, 8,  0.4f, 2200,  0.30f,0.5f, 0.01f, 0.25f,0.5f, 0.2f, 0.01f, 0.2f, 0.85f,0.2f, 0.40f), 0.2f, 0.0f, 120.0f),
            plus (preset ("Pad: Breath",      2, 3, 12, 0.5f, 3000,  0.15f,0.3f, 0.4f,  0.6f, 0.6f, 0.6f, 0.4f,  0.6f, 0.8f, 0.8f, 0.38f), 0.0f, 0.12f, 0.0f),
            plus (preset ("FX: Wind",         3, 3, 0,  0.5f, 1200,  0.55f,0.7f, 0.5f,  1.0f, 0.5f, 1.0f, 0.6f,  0.8f, 0.7f, 1.2f, 0.35f), 0.0f, 0.9f, 0.0f),
            route (route (plus (preset ("Matrix: Pulse Bass", 1, 0, 7, 0.45f, 650, 0.28f,0.45f, 0.004f,0.22f,0.2f,0.18f, 0.004f,0.2f,0.85f,0.14f,0.43f), 0.35f, 0.0f, 0.0f),
                          1, 1, 3, 0.75f), 2, 2, 1, 0.30f),
            route (route (preset ("Matrix: Living Pad", 2, 0, 11, 0.5f, 2800, 0.18f,0.3f, 0.7f,0.7f,0.7f,1.2f, 0.8f,0.5f,0.85f,1.4f,0.32f),
                          1, 2, 0, 0.08f), 2, 3, 3, 0.55f),
            // -- Curated production roles --
            route (plus (preset ("Bass: 808 Glide", 3, 2, 0, 0.18f, 340, 0.08f,0.18f, 0.002f,0.28f,0.5f,0.18f, 0.002f,0.3f,0.95f,0.18f,0.48f),
                         0.82f, 0.0f, 145.0f), 1, 5, 1, 0.22f),
            route (route (plus (preset ("Bass: Neuro Motion", 0, 0, 31, 0.5f, 720, 0.32f,0.28f, 0.004f,0.25f,0.35f,0.18f, 0.004f,0.25f,0.88f,0.16f,0.40f),
                                      0.28f, 0.02f, 35.0f), 1, 1, 1, 0.62f), 2, 2, 3, 0.48f),
            route (route (plus (preset ("Lead: Expressive", 0, 1, 9, 0.38f, 4200, 0.22f,0.42f, 0.006f,0.3f,0.45f,0.25f, 0.004f,0.18f,0.9f,0.28f,0.38f),
                                      0.10f, 0.0f, 85.0f), 1, 5, 1, 0.48f), 2, 1, 0, 0.035f),
            route (preset ("Keys: Analog Brass", 0, 1, 5, 0.42f, 1200, 0.24f,0.82f, 0.08f,0.42f,0.55f,0.3f, 0.035f,0.35f,0.78f,0.32f,0.38f),
                   1, 5, 1, 0.35f),
            route (preset ("Keys: Perc Organ", 1, 3, -3, 0.32f, 7800, 0.08f,0.15f, 0.002f,0.12f,0.7f,0.08f, 0.002f,0.08f,0.95f,0.12f,0.36f),
                   1, 5, 4, 0.28f),
            route (route (plus (preset ("Pad: Dark Motion", 2, 0, 16, 0.56f, 1650, 0.28f,0.22f, 1.1f,0.8f,0.75f,1.5f, 1.0f,0.7f,0.9f,1.8f,0.30f),
                                      0.08f, 0.06f, 0.0f), 1, 2, 1, 0.42f), 2, 1, 3, 0.30f),
            // -- Analog character & stereo chorus showcase presets (appended after legacy 0..26) --
            analog (route (preset ("Analog: Warm Poly", 0, 2, 9, 0.45f, 2400, 0.18f, 0.48f, 0.006f, 0.45f, 0.38f, 0.55f, 0.010f, 0.35f, 0.72f, 0.65f, 0.34f),
                           1, 5, 1, 0.32f), 0.28f, 0.38f, 0.52f),
            analog (route (plus (preset ("Analog: Juno Pad", 0, 1, 11, 0.42f, 1900, 0.14f, 0.36f, 0.55f, 0.85f, 0.65f, 1.3f, 0.65f, 0.6f, 0.85f, 1.6f, 0.30f),
                                 0.12f, 0.03f, 0.0f), 1, 2, 1, 0.24f), 0.22f, 0.32f, 0.75f),
            analog (route (preset ("Analog: Brass Swell", 0, 0, 7, 0.5f, 1150, 0.24f, 0.78f, 0.09f, 0.45f, 0.52f, 0.32f, 0.045f, 0.35f, 0.78f, 0.38f, 0.34f),
                           1, 5, 1, 0.36f), 0.34f, 0.28f, 0.40f),
            analog (plus (preset ("Bass: Analog Punch", 0, 1, 5, 0.42f, 620, 0.26f, 0.65f, 0.002f, 0.18f, 0.12f, 0.14f, 0.002f, 0.22f, 0.85f, 0.10f, 0.44f),
                          0.52f, 0.0f, 25.0f), 0.48f, 0.14f, 0.0f),
            analog (route (plus (preset ("Lead: Silk Mono", 0, 2, 10, 0.36f, 3400, 0.22f, 0.42f, 0.005f, 0.28f, 0.48f, 0.24f, 0.005f, 0.18f, 0.88f, 0.30f, 0.35f),
                                 0.14f, 0.0f, 95.0f), 1, 1, 0, 0.04f), 0.30f, 0.22f, 0.38f),
            analog (route (preset ("Keys: Dream Pluck", 0, 2, 8, 0.46f, 2200, 0.25f, 0.68f, 0.002f, 0.22f, 0.08f, 0.35f, 0.002f, 0.32f, 0.28f, 0.45f, 0.38f),
                           1, 5, 1, 0.40f), 0.20f, 0.28f, 0.58f),
        };

        // Controller sources are deliberately added only in previously empty
        // slots. At rest they contribute zero, so the bank's recalled sound is
        // unchanged while the most performance-oriented programs come alive.
        factoryPresets[17] = route (factoryPresets[17], 1, 7, 3, 0.32f); // Pad: Breath, pressure -> mix
        factoryPresets[23] = route (factoryPresets[23], 3, 6, 1, 0.34f); // Lead: Expressive, wheel -> cutoff
        factoryPresets[23] = route (factoryPresets[23], 4, 7, 4, 0.22f); // pressure -> level
        factoryPresets[26] = route (factoryPresets[26], 3, 8, 3, 0.38f); // Pad: Dark Motion, CC74 -> mix
        factoryPresets[26] = route (factoryPresets[26], 4, 7, 1, 0.24f); // pressure -> cutoff
        jassert (factoryPresets.size() == 33);
        jassert (validateFactoryPrograms().wasOk());
    }

    void SubSynthProcessor::prepareToPlay (double sampleRate, int)
    {
        synth.setCurrentPlaybackSampleRate (sampleRate);
        stereoChorus.prepare (sampleRate);
    }

    juce::AudioProcessorEditor* SubSynthProcessor::createEditor()
    {
        return new SubSynthEditor (*this, apvts);
    }

    void SubSynthProcessor::pullParams()
    {
        auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
        using Wave = dsp::Oscillator::Wave;

        params.osc1Wave    = (Wave) (int) get ("osc1");
        params.osc2Wave    = (Wave) (int) get ("osc2");
        params.detuneCents = get ("detune");
        params.oscMix      = get ("oscmix");
        params.cutoff      = get ("cutoff");
        params.resonance   = get ("reso");
        params.filterEnvAmt = get ("fenvamt");
        params.ampEnv    = { get ("aatt"), get ("adec"), get ("asus"), get ("arel") };
        params.filterEnv = { get ("fatt"), get ("fdec"), get ("fsus"), get ("frel") };
        params.subLevel   = get ("sublevel");
        params.noiseLevel = get ("noise");
        params.glideMs    = get ("glide");
        params.lfoShape[0] = (dsp::LfoShape) (int) get ("lfo1shape");
        params.lfoShape[1] = (dsp::LfoShape) (int) get ("lfo2shape");
        params.lfoRateHz[0] = get ("lfo1rate");
        params.lfoRateHz[1] = get ("lfo2rate");
        for (int slot = 0; slot < 4; ++slot)
        {
            const int n = slot + 1;   // a juce::String id would allocate on the audio thread
            params.modSlots[(size_t) slot].source = (dsp::ModSource) (int) get (ParameterId ("mod", n, "src"));
            params.modSlots[(size_t) slot].destination = (dsp::ModDestination) (int) get (ParameterId ("mod", n, "dst"));
            params.modSlots[(size_t) slot].amount = get (ParameterId ("mod", n, "amt"));
        }
        params.level  = get ("level");
        params.drive  = get ("drive");
        params.drift  = get ("drift");
        params.chorus = get ("chorus");
    }

    void SubSynthProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParams();
        buffer.clear();
        synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());

        if (buffer.getNumChannels() >= 2)
        {
            auto* l = buffer.getWritePointer (0);
            auto* r = buffer.getWritePointer (1);
            for (int n = 0; n < buffer.getNumSamples(); ++n)
                stereoChorus.process (l[n], r[n], params.chorus);
        }

        // Output protection: a resonant filter + many voices can overshoot
        // 0 dBFS hard; soft-limit rounds only the overs (unity below -0.5 dB).
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            for (int n = 0; n < buffer.getNumSamples(); ++n)
                d[n] = dsp::softLimit (d[n]);
        }
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::SubSynthProcessor();
}
#endif
