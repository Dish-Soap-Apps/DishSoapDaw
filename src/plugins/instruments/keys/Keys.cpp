#include "Keys.h"
#include "core/ParameterId.h"
#include "KeysEditor.h"
#include "dsp/Waveshaper.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    KeysVoice::KeysVoice (const KeysParams& sharedParams,
                          const dsp::ExpressiveSynthesiser& expressiveSynth)
        : params (sharedParams), expressionSource (expressiveSynth)
    {}

    void KeysVoice::setCurrentPlaybackSampleRate (double sampleRate)
    {
        juce::SynthesiserVoice::setCurrentPlaybackSampleRate (sampleRate);
        rate = sampleRate > 0.0 ? sampleRate : 48000.0;
        fm.prepare (rate);
        organ.prepare (rate);
    }

    dsp::keys::FmPatch KeysVoice::makeFmPatch() const noexcept
    {
        dsp::keys::FmPatch patch;
        patch.algorithm = params.algorithm;
        patch.feedback = params.feedback;
        patch.outputGain = 0.72f;
        for (size_t i = 0; i < 6; ++i)
        {
            patch.ratio[i] = params.ratio[i];
            patch.fixedHz[i] = params.frequencyMode[i] == 1 ? params.fixedHz[i] : 0.0f;
            patch.level[i] = params.level[i];
            patch.index[i] = params.index[i];
            patch.velocitySensitivity[i] = params.velocity[i];
            patch.keyScale[i] = params.keyScale[i];
            patch.envelope[i] = { params.attack[i], params.decay[i],
                                  params.sustain[i], params.release[i] };
        }
        return patch;
    }

    dsp::keys::TonewheelPatch KeysVoice::makeOrganPatch() const noexcept
    {
        dsp::keys::TonewheelPatch patch;
        patch.drawbars = params.drawbars;
        patch.keyClick = params.keyClick;
        patch.leakage = params.leakage;
        patch.percussion = params.percussion;
        patch.percussionThird = params.percussionHarmonic == 1;
        patch.chorusVibrato = params.chorus;
        patch.outputGain = 0.28f;
        return patch;
    }

    void KeysVoice::startNote (int midiNote, float velocity, juce::SynthesiserSound*, int wheel)
    {
        expression.startNote (expressionSource.expressionForChannel (
                                  expressionSource.channelForStartingVoice()), wheel);
        engine = params.engine;
        note = midiNote;
        chorusPhase = std::fmod ((double) midiNote * 0.173, (double) dsp::keys::twoPi);
        if (engine == 0) fm.noteOn (midiNote, velocity, makeFmPatch());
        else             organ.noteOn (midiNote, velocity, makeOrganPatch());
        updateExpression();
    }

    void KeysVoice::stopNote (float, bool allowTailOff)
    {
        if (engine == 0) fm.noteOff(); else organ.noteOff();
        if (! allowTailOff)
        {
            fm.reset(); organ.reset();
            clearCurrentNote();
        }
    }

    void KeysVoice::updateExpression() noexcept
    {
        const float bend = expression.pitchBendSemitones();
        fm.setPitchBend (bend); fm.setPressure (expression.pressure()); fm.setTimbre (expression.timbre());
        organ.setPitchBend (bend); organ.setPressure (expression.pressure()); organ.setTimbre (expression.timbre());
    }

    void KeysVoice::pitchWheelMoved (int value) { expression.pitchWheelMoved (value); updateExpression(); }
    void KeysVoice::controllerMoved (int cc, int value) { expression.controllerMoved (cc, value); updateExpression(); }
    void KeysVoice::aftertouchChanged (int value) { expression.aftertouchChanged (value); updateExpression(); }
    void KeysVoice::channelPressureChanged (int value) { expression.channelPressureChanged (value); updateExpression(); }

    void KeysVoice::renderNextBlock (juce::AudioBuffer<float>& output, int start, int count)
    {
        const bool stereo = output.getNumChannels() > 1;
        const float pan = engine == 0
            ? (((float) (note % 12) / 11.0f) * 2.0f - 1.0f) * params.width : 0.0f;
        const float angle = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
        const float gainL = std::cos (angle), gainR = std::sin (angle);
        for (int sample = start; sample < start + count; ++sample)
        {
            const float value = engine == 0 ? fm.next() : organ.next ((float) chorusPhase);
            chorusPhase += dsp::keys::twoPi * 5.6 / rate;
            if (chorusPhase >= dsp::keys::twoPi) chorusPhase -= dsp::keys::twoPi;
            output.addSample (0, sample, value * (stereo && engine == 0 ? gainL : 1.0f));
            if (stereo) output.addSample (1, sample, value * (engine == 0 ? gainR : 1.0f));
            if ((engine == 0 && ! fm.isActive()) || (engine == 1 && ! organ.isActive()))
            {
                clearCurrentNote();
                break;
            }
        }
    }

    APVTS::ParameterLayout KeysProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "engine", 1 }, "Engine",
                    StringArray { "FM", "Tonewheel" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "algorithm", 1 }, "Algorithm",
                    StringArray { "Three Pairs", "Two Stacks", "Metal Stack", "Additive" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "feedback", 1 }, "Feedback",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.04f));

        for (int op = 1; op <= 6; ++op)
        {
            const auto n = String (op);
            result.add (std::make_unique<AudioParameterChoice> (ParameterID { "op" + n + "mode", 1 },
                        "Operator " + n + " Mode", StringArray { "Ratio", "Fixed" }, 0));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "ratio", 1 },
                        "Operator " + n + " Ratio", NormalisableRange<float> (0.25f, 16.0f, 0.01f, 0.45f), op == 1 ? 1.0f : 2.0f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "freq", 1 },
                        "Operator " + n + " Fixed Frequency", NormalisableRange<float> (20.0f, 12000.0f, 1.0f, 0.3f), 440.0f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "level", 1 },
                        "Operator " + n + " Level", NormalisableRange<float> (0.0f, 1.0f, 0.001f), op == 1 ? 0.75f : 0.0f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "index", 1 },
                        "Operator " + n + " Index", NormalisableRange<float> (0.0f, 8.0f, 0.001f, 0.45f), op == 2 ? 2.0f : 0.0f));
            auto env = [&] (const juce::String& suffix, const juce::String& name, float max, float def)
            {
                result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + suffix, 1 },
                            "Operator " + n + " " + name,
                            NormalisableRange<float> (0.0f, max, 0.001f, 0.4f), def));
            };
            env ("att", "Attack", 8.0f, 0.002f); env ("dec", "Decay", 12.0f, 0.5f);
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "sus", 1 },
                        "Operator " + n + " Sustain", NormalisableRange<float> (0.0f, 1.0f, 0.001f), op == 1 ? 0.8f : 0.0f));
            env ("rel", "Release", 12.0f, 0.2f);
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "vel", 1 },
                        "Operator " + n + " Velocity", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "op" + n + "key", 1 },
                        "Operator " + n + " Key Scale", NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));
        }

        const char* footage[] { "16", "5 1/3", "8", "4", "2 2/3", "2", "1 3/5", "1 1/3", "1" };
        for (int i = 0; i < 9; ++i)
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "draw" + String (i + 1), 1 },
                        String (footage[i]) + " ft Drawbar",
                        NormalisableRange<float> (0.0f, 1.0f, 0.001f), i == 0 || i == 2 ? 0.8f : 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "click", 1 }, "Key Click",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.2f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "leakage", 1 }, "Leakage",
                    NormalisableRange<float> (0.0f, 0.15f, 0.0001f), 0.015f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "percussion", 1 }, "Percussion",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "percharm", 1 }, "Percussion Harmonic",
                    StringArray { "Second", "Third" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "chorus", 1 }, "Chorus Vibrato",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.22f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "rotary", 1 }, "Rotary Speed",
                    StringArray { "Stop", "Slow", "Fast" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "rotarymix", 1 }, "Rotary Mix",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone",
                    NormalisableRange<float> (800.0f, 20000.0f, 1.0f, 0.35f), 15000.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Stereo Width",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.4f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Output",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.206f));
        // Appended finishing FX stage (preserving all legacy parameter indices).
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Warmth",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "fxchorus", 1 }, "Stereo Chorus",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        return result;
    }

    KeysProcessor::KeysProcessor() : PluginBase ("Dish Soap Keys", layout(), true)
    {
        synth.addSound (new KeysSound());
        for (size_t i = 0; i < voices.size(); ++i)
            voices[i] = synth.addVoice (new KeysVoice (params, synth));
        tailSeconds = 12.0f;

        using P = std::pair<juce::String, float>;
        auto fmPreset = [] (juce::String name, const dsp::keys::FmPatch& patch,
                            float tone = 15000.0f, float width = 0.4f, float out = 0.206f)
        {
            std::vector<P> values { { "engine", 0.0f }, { "algorithm", (float) patch.algorithm },
                                    { "feedback", patch.feedback }, { "tone", tone },
                                    { "width", width }, { "level", out } };
            for (int i = 0; i < 6; ++i)
            {
                const auto n = juce::String (i + 1);
                values.insert (values.end(), {
                    { "op" + n + "mode", patch.fixedHz[(size_t) i] > 0.0f ? 1.0f : 0.0f },
                    { "op" + n + "ratio", patch.ratio[(size_t) i] },
                    { "op" + n + "freq", patch.fixedHz[(size_t) i] > 0.0f ? patch.fixedHz[(size_t) i] : 440.0f },
                    { "op" + n + "level", patch.level[(size_t) i] },
                    { "op" + n + "index", patch.index[(size_t) i] },
                    { "op" + n + "att", patch.envelope[(size_t) i].attack },
                    { "op" + n + "dec", patch.envelope[(size_t) i].decay },
                    { "op" + n + "sus", patch.envelope[(size_t) i].sustain },
                    { "op" + n + "rel", patch.envelope[(size_t) i].release },
                    { "op" + n + "vel", patch.velocitySensitivity[(size_t) i] },
                    { "op" + n + "key", patch.keyScale[(size_t) i] } });
            }
            return FactoryPreset { std::move (name), std::move (values) };
        };
        auto organPreset = [] (juce::String name, std::array<float, 9> bars,
                               float click, float percussion, float chorus, int rotaryMode,
                               float tone, float out)
        {
            std::vector<P> values { { "engine", 1.0f }, { "click", click }, { "leakage", 0.015f },
                                    { "percussion", percussion }, { "percharm", 1.0f },
                                    { "chorus", chorus }, { "rotary", (float) rotaryMode },
                                    { "rotarymix", 1.0f }, { "tone", tone }, { "level", out } };
            for (int i = 0; i < 9; ++i) values.push_back ({ "draw" + juce::String (i + 1), bars[(size_t) i] });
            return FactoryPreset { std::move (name), std::move (values) };
        };

        auto init = dsp::keys::electricPianoPatch();
        init.algorithm = 3; init.ratio = { 1, 2, 3, 4, 5, 6 };
        init.level = { 0.72f, 0, 0, 0, 0, 0 }; init.index.fill (0.0f);
        for (auto& env : init.envelope) env = { 0.002f, 0.5f, 0.8f, 0.2f };
        auto softEp = dsp::keys::electricPianoPatch(); softEp.index[1] = 1.45f; softEp.outputGain = 0.5f;
        auto dyno = dsp::keys::electricPianoPatch(); dyno.index[1] = 4.2f; dyno.feedback = 0.1f;
        auto glassEp = dsp::keys::electricPianoPatch(); glassEp.ratio[1] = 7.0f; glassEp.ratio[5] = 5.01f;
        auto vibra = dsp::keys::malletPatch(); vibra.envelope[0].decay = 2.4f; vibra.envelope[2].decay = 1.8f;
        auto tube = dsp::keys::bellPatch(); tube.ratio[1] = 3.76f; tube.envelope[0].decay = 5.5f;
        auto rubber = dsp::keys::bassPatch(); rubber.index[1] = 3.8f; rubber.feedback = 0.24f;
        auto electricBass = dsp::keys::bassPatch(); electricBass.ratio[1] = 2.0f; electricBass.index[1] = 1.5f;

        auto withFx = [] (FactoryPreset p, float drv, float cho, float rm)
        {
            p.values.push_back ({ "drive", drv });
            p.values.push_back ({ "fxchorus", cho });
            p.values.push_back ({ "room", rm });
            return p;
        };

        // Output is calibrated like the other instrument banks: every program
        // plays its KeysAuditionRender --all-presets phrase at Init's level,
        // -22.9 dBFS RMS, and Init sits on the shared -12 dBFS peak reference
        // (InstrumentLevelAudit). The old 0.58-0.84 values predate that
        // reference and played 4 to 15 dB hot.
        factoryPresets = {
            fmPreset ("Init", init),
            fmPreset ("EP: Classic Tines", dsp::keys::electricPianoPatch(), 14500.0f, 0.45f, 0.143f),
            fmPreset ("EP: Soft Suitcase", softEp, 9800.0f, 0.65f, 0.138f),
            fmPreset ("EP: Hard Dyno", dyno, 18500.0f, 0.55f, 0.151f),
            fmPreset ("EP: Glass Chorus", glassEp, 16800.0f, 0.9f, 0.142f),
            fmPreset ("Mallet: Marimba", dsp::keys::malletPatch(), 11200.0f, 0.34f, 0.427f),
            fmPreset ("Mallet: Vibraphone", vibra, 14200.0f, 0.72f, 0.386f),
            fmPreset ("Bell: Crystal", dsp::keys::bellPatch(), 19000.0f, 0.8f, 0.207f),
            fmPreset ("Bell: Tubular", tube, 15800.0f, 0.6f, 0.206f),
            fmPreset ("Bass: Solid FM", dsp::keys::bassPatch(), 7200.0f, 0.2f, 0.351f),
            fmPreset ("Bass: Rubber", rubber, 8600.0f, 0.25f, 0.333f),
            fmPreset ("Bass: Electric", electricBass, 6800.0f, 0.3f, 0.285f),
            organPreset ("Organ: Jazz 808", { .82f,0,.72f,.48f,0,.22f,0,0,.08f }, .16f,.30f,.28f,1,15000,.380f),
            organPreset ("Organ: Gospel Shout", { 1,.35f,1,.86f,.38f,.64f,.22f,.18f,.30f }, .28f,.22f,.16f,2,17500,.325f),
            organPreset ("Organ: Rock Full", { 1,.55f,1,.9f,.45f,.72f,.25f,.2f,.36f }, .30f,.12f,.12f,2,18500,.331f),
            organPreset ("Organ: Ballad Warm", { .72f,0,.82f,.36f,0,.18f,0,0,0 }, .10f,.18f,.42f,1,9200,.379f),
            organPreset ("Organ: Percussive Trio", { 0,0,.82f,.32f,0,.12f,0,0,0 }, .20f,.72f,.12f,1,16000,.357f),
            organPreset ("Organ: Theatre Wide", { .65f,.22f,.86f,.58f,.30f,.46f,.26f,.16f,.22f }, .14f,.08f,.55f,1,13500,.413f),
            organPreset ("Organ: Chapel Stop", { .85f,.14f,.9f,.38f,.12f,.20f,.08f,0,.05f }, .05f,0,.08f,0,10500,.346f),
            organPreset ("Organ: Fast Leslie Lead", { .35f,0,1,.84f,.24f,.68f,.18f,.12f,.20f }, .34f,.25f,.10f,2,19000,.338f),
            // -- Studio finishing showcase presets (appended after legacy 0..19) --
            withFx (fmPreset ("EP: Lush Suitcase", dsp::keys::electricPianoPatch(), 12500.0f, 0.55f, 0.258f), 0.28f, 0.50f, 0.28f),
            withFx (fmPreset ("EP: Dream Tines", glassEp, 15200.0f, 0.85f, 0.255f), 0.18f, 0.64f, 0.40f),
            withFx (fmPreset ("Bell: Cathedral", dsp::keys::bellPatch(), 17500.0f, 0.80f, 0.255f), 0.12f, 0.45f, 0.52f),
            withFx (organPreset ("Organ: Studio Room", { .82f,0,.72f,.48f,0,.22f,0,0,.08f }, .18f,.30f,.28f,1,14200,.469f), 0.32f, 0.16f, 0.26f)
        };
        jassert (factoryPresets.size() == 24);
        jassert (validateFactoryPrograms().wasOk());
    }

    void KeysProcessor::prepareToPlay (double sampleRate, int)
    {
        hostRate = sampleRate > 0.0 ? sampleRate : 48000.0;
        synth.setCurrentPlaybackSampleRate (hostRate);
        rotary.prepare (hostRate);
        for (auto& s : driveSat) s.reset();
        driveWasActive = false;
        stereoChorus.prepare (hostRate);
        roomVerb.prepare (hostRate);
        roomVerb.setRoomSize (0.48f);
        roomVerb.setLowCut (180.0f);
        roomVerb.setModulation (0.22f);
        roomWasActive = false;
        toneState = {};
        pullParams();
        previousEngine = params.engine;
    }

    void KeysProcessor::pullParams()
    {
        // Ids are plain C strings here: this runs on the audio thread every
        // block, and a juce::String id would allocate on each lookup.
        auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
        params.engine = (int) get ("engine"); params.algorithm = (int) get ("algorithm");
        params.feedback = get ("feedback");
        for (int i = 0; i < 6; ++i)
        {
            const int n = i + 1;
            params.frequencyMode[(size_t) i] = (int) get (ParameterId ("op", n, "mode"));
            params.ratio[(size_t) i] = get (ParameterId ("op", n, "ratio"));
            params.fixedHz[(size_t) i] = get (ParameterId ("op", n, "freq"));
            params.level[(size_t) i] = get (ParameterId ("op", n, "level"));
            params.index[(size_t) i] = get (ParameterId ("op", n, "index"));
            params.attack[(size_t) i] = get (ParameterId ("op", n, "att"));
            params.decay[(size_t) i] = get (ParameterId ("op", n, "dec"));
            params.sustain[(size_t) i] = get (ParameterId ("op", n, "sus"));
            params.release[(size_t) i] = get (ParameterId ("op", n, "rel"));
            params.velocity[(size_t) i] = get (ParameterId ("op", n, "vel"));
            params.keyScale[(size_t) i] = get (ParameterId ("op", n, "key"));
        }
        for (int i = 0; i < 9; ++i) params.drawbars[(size_t) i] = get (ParameterId ("draw", i + 1));
        params.keyClick = get ("click"); params.leakage = get ("leakage");
        params.percussion = get ("percussion"); params.percussionHarmonic = (int) get ("percharm");
        params.chorus = get ("chorus"); params.rotaryMode = (int) get ("rotary");
        params.rotaryMix = get ("rotarymix"); params.tone = get ("tone");
        params.width = get ("width"); params.levelOut = get ("level");
        params.drive = get ("drive"); params.fxChorus = get ("fxchorus"); params.room = get ("room");
    }

    void KeysProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParams();
        if (previousEngine != params.engine)
        {
            synth.allNotesOff (0, false);
            previousEngine = params.engine;
        }
        buffer.clear();
        synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());

        // Which notes are sounding, for the editor's keyboard.
        std::array<juce::uint32, 4> sounding {};
        for (const auto* voice : voices)
        {
            const int playing = voice != nullptr ? voice->getCurrentlyPlayingNote() : -1;
            if (playing >= 0 && playing < 128)
                sounding[(size_t) (playing >> 5)] |= (juce::uint32) 1 << (playing & 31);
        }
        for (size_t i = 0; i < sounding.size(); ++i)
            uiNotesSounding[i].store (sounding[i], std::memory_order_relaxed);

        rotary.setMode (params.rotaryMode);
        const bool driveActive = params.drive > 1.0e-4f;
        const bool roomActive  = params.room > 1.0e-4f;
        if (! driveActive && driveWasActive)
        {
            for (auto& s : driveSat) s.reset();
            driveWasActive = false;
        }
        if (roomActive)
            roomVerb.setParams (0.28f + params.room * 0.42f, 0.42f, 1.0f, params.room * 0.45f);
        else if (roomWasActive)
        {
            roomVerb.reset();
            roomWasActive = false;
        }
        const float toneCoeff = 1.0f - std::exp (-dsp::keys::twoPi * params.tone / (float) hostRate);
        float peakL = 0.0f, peakR = 0.0f;
        auto event = midi.begin();
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            while (event != midi.end() && (*event).samplePosition <= sample)
            {
                if ((*event).getMessage().isAllSoundOff())
                {
                    rotary.reset();
                    stereoChorus.reset();
                    roomVerb.reset();
                    for (auto& s : driveSat) s.reset();
                    driveWasActive = false;
                    roomWasActive = false;
                    toneState = {};
                }
                ++event;
            }
            float left = buffer.getSample (0, sample), right = buffer.getNumChannels() > 1
                ? buffer.getSample (1, sample) : left;
            if (params.engine == 1)
            {
                const float mono = (left + right) * 0.5f;
                const auto wet = rotary.process (mono);
                left = mono + (wet[0] - mono) * params.rotaryMix;
                right = mono + (wet[1] - mono) * params.rotaryMix;
            }
            if (driveActive)
            {
                const float g = 1.0f + params.drive * 3.4f;
                const float scale = (1.0f + 0.30f * params.drive) / g;
                left  = driveSat[0].process (left,  g, scale);
                right = driveSat[1].process (right, g, scale);
                driveWasActive = true;
            }
            toneState[0] += (left - toneState[0]) * toneCoeff;
            toneState[1] += (right - toneState[1]) * toneCoeff;
            left  = toneState[0];
            right = toneState[1];
            stereoChorus.process (left, right, params.fxChorus);
            if (roomActive)
            {
                roomVerb.process (left, right);
                roomWasActive = true;
            }
            left = dsp::softLimit (left * params.levelOut);
            right = dsp::softLimit (right * params.levelOut);
            buffer.setSample (0, sample, left);
            if (buffer.getNumChannels() > 1) buffer.setSample (1, sample, right);
            peakL = std::max (peakL, std::abs (left)); peakR = std::max (peakR, std::abs (right));
        }
        uiOutputLeft.store (peakL); uiOutputRight.store (peakR);
        uiHornHz.store (rotary.currentHornHz()); uiDrumHz.store (rotary.currentDrumHz());
        midi.clear();
    }

    juce::AudioProcessorEditor* KeysProcessor::createEditor() { return new KeysEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::KeysProcessor(); }
#endif
