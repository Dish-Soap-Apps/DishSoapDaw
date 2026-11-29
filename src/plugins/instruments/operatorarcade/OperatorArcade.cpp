#include "OperatorArcade.h"
#include "OperatorArcadeEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, OperatorArcadeProcessor::operatorCount> operatorNames {{
            "op1", "op2", "op3", "op4", "op5", "op6"
        }};
        constexpr std::array<const char*, 12> globalIds {{
            "brightness", "motionRate", "motionDepth", "cutoff", "resonance", "drive",
            "chorus", "delay", "reverb", "width", "phaseSpread", "output"
        }};
    }

    juce::AudioProcessorValueTreeState::ParameterLayout OperatorArcadeProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        const StringArray routes { "OUT", "OP 1", "OP 2", "OP 3", "OP 4", "OP 5", "OP 6" };
        for (int op = 1; op <= operatorCount; ++op)
        {
            const auto prefix = "op" + String (op);
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Ratio", 1 },
                "Operator " + String (op) + " Ratio", NormalisableRange<float> (.125f, 16, .001f, .42f),
                op == 1 ? 1.0f : (float) op));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Level", 1 },
                "Operator " + String (op) + " Output", NormalisableRange<float> (0, 1, .001f), op == 1 ? .8f : 0));
            result.add (std::make_unique<AudioParameterChoice> (ParameterID { prefix + "Route", 1 },
                "Operator " + String (op) + " Route", routes, op == 1 ? 0 : op - 1));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Amount", 1 },
                "Operator " + String (op) + " Modulation", NormalisableRange<float> (0, 12, .001f, .48f),
                op == 1 ? 0 : 1.5f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Attack", 1 },
                "Operator " + String (op) + " Attack", NormalisableRange<float> (.001f, 8, .001f, .32f), .004f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Decay", 1 },
                "Operator " + String (op) + " Decay", NormalisableRange<float> (.02f, 14, .001f, .35f),
                op == 1 ? 2.8f : .7f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Sustain", 1 },
                "Operator " + String (op) + " Sustain", NormalisableRange<float> (0, 1, .001f),
                op == 1 ? .7f : 0));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Release", 1 },
                "Operator " + String (op) + " Release", NormalisableRange<float> (.01f, 10, .001f, .35f), .35f));
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Velocity", 1 },
                "Operator " + String (op) + " Velocity", NormalisableRange<float> (0, 1, .001f), .6f));
            result.add (std::make_unique<AudioParameterBool> (ParameterID { prefix + "Lock", 1 },
                "Operator " + String (op) + " Mutation Lock", false));
        }
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "pitchRange", 1 }, "Pitch Bend Range",
                    StringArray { "2 ST", "12 ST", "24 ST", "48 ST" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "brightness", 1 }, "FM Brightness",
                    NormalisableRange<float> (0, 1, .001f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionRate", 1 }, "Motion Rate",
                    NormalisableRange<float> (.01f, 12, .001f, .35f), .24f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionDepth", 1 }, "Motion Depth",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cutoff", 1 }, "Filter Cutoff",
                    NormalisableRange<float> (120, 20000, 1, .30f), 18000));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Filter Resonance",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive",
                    NormalisableRange<float> (0, 1, .001f), .10f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "chorus", 1 }, "Chorus",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "delay", 1 }, "Delay",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "reverb", 1 }, "Reverb",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .76f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "phaseSpread", 1 }, "Phase Spread",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-30, 6, .1f), -10.7f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mutation", 1 }, "Mutation Amount",
                    NormalisableRange<float> (0, 1, .001f), .35f));
        result.add (std::make_unique<AudioParameterInt> (ParameterID { "seed", 1 }, "Mutation Seed", 1, 9999, 1977));
        // Off to On mutates once, exactly like the editor's Mutate button, so
        // automation and agents can mutate a patch too. Appended: IDs stay put.
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "mutateTrigger", 1 }, "Mutate Trigger", false));
        return result;
    }

    OperatorArcadeProcessor::OperatorArcadeProcessor()
        : PluginBase ("Operator Arcade", layout(), Kind::synth)
    {
        tailSeconds = 10.0f;
        cacheParameters();

        static constexpr std::array<const char*, 32> names {{
            "Init Arcade", "Glass Token", "Tine Cabinet", "Copper Bell", "Soft EP Stack", "Neon Marimba",
            "Digital Harp", "Coin Op Pluck", "Blue Algorithm", "Prism Keys", "Velvet Ratios", "Crystal Ladder",
            "Hollow Fifths", "Ice Carrier", "Warm Parallel", "Chrome Choir", "Orbit Stack", "Slow Attractor",
            "Crossfade Maze", "Satellite Bell", "Recursive Bloom", "Liquid Operators", "Phase Aquarium",
            "Night Algorithm", "Boss Level Bass", "Broken Cabinet", "Feedback Sprite", "Arcade Alarm",
            "Prepared Matrix", "Impossible Organ", "Mutation Garden", "Final Continue"
        }};
        static constexpr std::array<std::array<int, operatorCount>, 8> algorithms {{
            {{0,1,0,3,0,5}}, {{0,1,2,3,4,5}}, {{0,1,2,0,4,5}}, {{0,0,0,0,0,0}},
            {{0,1,4,3,6,5}}, {{0,1,1,1,1,1}}, {{0,1,2,2,4,4}}, {{0,3,1,5,6,4}}
        }};
        // Every bank puts its fundamental on the played note. Banks 3 and 6 are
        // their first versions an octave up: their 0.5 carriers sounded an
        // octave low (bank 6's top modulator stops at the 16 limit; even, so
        // the output keeps only odd harmonics). Bank 2's second modulator is 1,
        // not 0.5, whose sidebands fell on half the note and made the harder
        // programs sound an octave low or a fifth high.
        static constexpr std::array<std::array<float, operatorCount>, 8> ratioBanks {{
            {{1,14,1,1.01f,2,3}}, {{1,2,3,4,5,6}}, {{1,1,2,3,4,7}}, {{1,2,3,4,6,8}},
            {{1,1.003f,2.01f,2.997f,5.01f,8}}, {{1,2.71f,5.43f,1,4.17f,7.11f}},
            {{1,2,4,12,6,16}}, {{1,1.414f,2.414f,3.14f,5.2f,7.3f}}
        }};
        // Calibrated from the production audition phrase so browsing the bank
        // changes character, not apparent loudness. The target is -31 dBFS RMS.
        static constexpr std::array<float, 32> calibratedOutput {{
            -8.5f, -12.0f, -13.3f, -13.3f, -12.6f, -12.1f, -9.9f, -10.4f,
            -14.5f, -12.7f, -13.9f, -13.6f, -12.9f, -12.8f, -9.3f, -9.9f,
            -15.0f, -13.0f, -14.4f, -14.0f, -13.4f, -11.9f, -8.3f, -8.2f,
            -14.4f, -9.1f, -13.8f, -15.2f, -13.1f, -9.8f, -5.1f, -13.7f
        }};

        for (int program = 0; program < 32; ++program)
        {
            const int algorithm = program % 8;
            const int group = program / 8;
            std::vector<std::pair<juce::String, float>> presetValues;
            for (int op = 0; op < operatorCount; ++op)
            {
                const auto prefix = "op" + juce::String (op + 1);
                const int route = algorithms[(size_t) algorithm][(size_t) op];
                float direct = route == 0 ? (.72f / std::sqrt ((float) (1 + (algorithm == 3 ? op : 0)))) : 0.0f;
                if (program == 0) direct = op == 0 ? .82f : 0.0f;
                const float variation = std::fmod ((float) (program * 17 + op * 11), 23.0f) / 23.0f;
                // Carriers and the modulators that drive them take the bank's
                // ratio exactly: a detuned carrier moved the pitch (up to ~40
                // cents), and a detuned direct modulator puts a sideband beside
                // the carrier (at 1:2 its lower sideband folds back next to it)
                // that pulls the pitch. Deeper modulators keep the variation,
                // which only shades the timbre, within the 16 ratio limit.
                const bool exact = route == 0 || algorithms[(size_t) algorithm][(size_t) (route - 1)] == 0;
                const float ratio = program == 0 ? (op == 0 ? 1.0f : (float) (op + 1))
                    : juce::jmin (16.0f, ratioBanks[(size_t) algorithm][(size_t) op]
                        * (exact ? 1.0f : 1.0f + (variation - .5f) * .018f * (float) group));
                const float amount = route == 0 ? 0.0f
                    : juce::jlimit (.1f, 12.0f, .7f + variation * (1.6f + (float) group * 1.1f));
                const float attack = group == 2 ? .08f + variation * .8f : .001f + variation * .018f;
                const float decayTime = .18f + variation * (1.3f + (float) group * 1.1f);
                const float sustainValue = route == 0 ? juce::jlimit (0.0f, 1.0f,
                                                       .42f + variation * .42f - (float) group * .08f)
                                                       : variation * .16f;
                const float releaseTime = .12f + variation * (.7f + (float) group * .65f);
                presetValues.insert (presetValues.end(), {
                    {prefix+"Ratio",ratio},{prefix+"Level",direct},{prefix+"Route",(float)route},
                    {prefix+"Amount",amount},{prefix+"Attack",attack},{prefix+"Decay",decayTime},
                    {prefix+"Sustain",sustainValue},{prefix+"Release",releaseTime},
                    {prefix+"Velocity",juce::jlimit(0.0f,1.0f,.42f+variation*.48f)},{prefix+"Lock",0}
                });
            }
            const float brightnessValue = juce::jlimit (0.0f, 1.0f,
                .25f + .18f * (float) group + .05f * (float) algorithm);
            presetValues.insert (presetValues.end(), {
                {"pitchRange",(float)juce::jmin(3,group)},{"brightness",brightnessValue},
                {"motionRate",.08f + .13f * (float)(algorithm+1)},
                {"motionDepth",group==0?.04f:.12f+.10f*(float)group},
                {"cutoff",juce::jmax(900.0f,18500.0f-(float)group*3300.0f-(float)algorithm*420.0f)},
                {"resonance",.08f+.07f*(float)group},{"drive",.08f+.12f*(float)group},
                {"chorus",.05f+.10f*(float)((program+1)%4)},
                {"delay",group<2?.04f:.14f+.05f*(float)algorithm},
                {"reverb",.06f+.12f*(float)group},{"width",.62f+.11f*(float)group},
                {"phaseSpread",.06f+.12f*(float)group},{"output",calibratedOutput[(size_t)program]},
                {"mutation",.25f+.12f*(float)group},{"seed",(float)(1977+program*97)}
            });
            factoryPresets.push_back ({ names[(size_t) program], std::move (presetValues) });
        }
        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
        apvts.addParameterListener ("mutateTrigger", this);
        startTimerHz (30);
    }

    OperatorArcadeProcessor::~OperatorArcadeProcessor()
    {
        stopTimer();
        apvts.removeParameterListener ("mutateTrigger", this);
    }

    void OperatorArcadeProcessor::parameterChanged (const juce::String& parameterId, float value)
    {
        // Runs on whichever thread moved the trigger (the audio thread for
        // automation), so a press is only counted here.
        if (parameterId != "mutateTrigger") return;
        const bool on = value > .5f;
        const bool wasOn = mutateTriggerOn.exchange (on);
        if (on && ! wasOn && ! restoringState.load())
            mutateRequests.fetch_add (1);
    }

    void OperatorArcadeProcessor::timerCallback()
    {
        // Presses that land between two ticks collapse into one mutation.
        const auto requested = mutateRequests.load();
        if (requested == handledMutateRequests) return;
        handledMutateRequests = requested;
        mutatePatch();
    }

    void OperatorArcadeProcessor::setStateInformation (const void* data, int size)
    {
        // A trigger saved On is part of the stored patch, not a new press:
        // mutating here would change the project it just reloaded.
        restoringState.store (true);
        PluginBase::setStateInformation (data, size);
        restoringState.store (false);
    }

    void OperatorArcadeProcessor::cacheParameters()
    {
        for (int op = 0; op < operatorCount; ++op)
        {
            const auto prefix = juce::String (operatorNames[(size_t) op]);
            auto& p = operatorParameters[(size_t) op];
            p.ratio = apvts.getRawParameterValue (prefix + "Ratio");
            p.level = apvts.getRawParameterValue (prefix + "Level");
            p.route = apvts.getRawParameterValue (prefix + "Route");
            p.amount = apvts.getRawParameterValue (prefix + "Amount");
            p.attack = apvts.getRawParameterValue (prefix + "Attack");
            p.decay = apvts.getRawParameterValue (prefix + "Decay");
            p.sustain = apvts.getRawParameterValue (prefix + "Sustain");
            p.release = apvts.getRawParameterValue (prefix + "Release");
            p.velocity = apvts.getRawParameterValue (prefix + "Velocity");
            p.locked = apvts.getRawParameterValue (prefix + "Lock");
        }
        for (size_t index = 0; index < globalParameters.size(); ++index)
            globalParameters[index] = apvts.getRawParameterValue (globalIds[index]);
        pitchRangeParameter = apvts.getRawParameterValue ("pitchRange");
        mutationParameter = apvts.getRawParameterValue ("mutation");
        seedParameter = apvts.getRawParameterValue ("seed");
    }

    void OperatorArcadeProcessor::prepareToPlay (double newSampleRate, int)
    {
        sampleRate = juce::jmax (8000.0, newSampleRate);
        voices = {};
        pitchBend.fill (0.0f);
        channelPressure.fill (0.0f);
        channelTimbre.fill (0.0f);
        ageCounter = 0;
        sustainDown = false;
        expression = 1.0f;
        modWheel = 0.0f;
        motionPhase = chorusPhase = 0.0;
        chorusWrite = echoWrite = reverbWrite = scopeDivider = 0;
        filterIc1 = filterIc2 = dcInput = dcOutput = {};
        for (auto& channel : chorusDelay) channel.assign ((size_t) std::ceil (sampleRate * .05), 0.0f);
        for (auto& channel : echoDelay) channel.assign ((size_t) std::ceil (sampleRate * .42), 0.0f);
        for (auto& channel : reverbDelay) channel.assign ((size_t) std::ceil (sampleRate * .12), 0.0f);

        smoothersReady = false;
        pullParameters();
        for (auto& op : operatorParameters)
        {
            const std::array<float, 8> initial {{ op.ratio->load(), op.level->load(), op.amount->load(),
                op.attack->load(), op.decay->load(), op.sustain->load(), op.release->load(), op.velocity->load() }};
            for (size_t index = 0; index < op.smoothers.size(); ++index)
            {
                op.smoothers[index].reset (sampleRate, .025);
                op.smoothers[index].setCurrentAndTargetValue (initial[index]);
            }
        }
        for (size_t index = 0; index < globalSmoothers.size(); ++index)
        {
            globalSmoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            globalSmoothers[index].setCurrentAndTargetValue (globalParameters[index]->load());
        }
        smoothersReady = true;
        for (auto& value : uiOperatorEnergy) value.store (0.0f);
        for (auto& value : uiScope) value.store (0.0f);
        uiScopeWrite.store (0);
    }

    void OperatorArcadeProcessor::pullParameters()
    {
        for (int index = 0; index < operatorCount; ++index)
        {
            auto& op = operatorParameters[(size_t) index];
            const std::array<float, 8> values {{ op.ratio->load(), op.level->load(), op.amount->load(),
                op.attack->load(), op.decay->load(), op.sustain->load(), op.release->load(), op.velocity->load() }};
            if (smoothersReady)
                for (size_t value = 0; value < values.size(); ++value)
                    op.smoothers[value].setTargetValue (values[value]);
            uiRoutes[(size_t) index].store ((int) op.route->load());
        }
        if (smoothersReady)
            for (size_t index = 0; index < globalSmoothers.size(); ++index)
                globalSmoothers[index].setTargetValue (globalParameters[index]->load());
    }

    OperatorArcadeProcessor::Voice& OperatorArcadeProcessor::allocateVoice()
    {
        for (auto& voice : voices)
            if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    void OperatorArcadeProcessor::handleMidi (const juce::MidiMessage& message)
    {
        const int channel = juce::jlimit (0, 15, message.getChannel() - 1);
        if (message.isNoteOn())
        {
            auto& voice = allocateVoice();
            voice = {};
            voice.note = message.getNoteNumber();
            voice.channel = message.getChannel();
            voice.velocity = message.getFloatVelocity();
            voice.pressure = channelPressure[(size_t) channel];
            voice.timbre = channelTimbre[(size_t) channel];
            voice.keyDown = true;
            voice.age = ++ageCounter;
            const float spread = globalParameters[(size_t) phaseSpread]->load();
            for (int op = 0; op < operatorCount; ++op)
            {
                voice.phase[(size_t) op] = std::fmod ((double) message.getNoteNumber() * (op + 3) * .071
                                                     + spread * (float) op * .73f, (double) twoPi);
                voice.stage[(size_t) op] = 1;
            }
        }
        else if (message.isNoteOff())
        {
            for (auto& voice : voices)
                if (voice.note == message.getNoteNumber() && voice.channel == message.getChannel() && voice.keyDown)
                {
                    voice.keyDown = false;
                    voice.sustained = sustainDown;
                    if (! voice.sustained)
                        for (int op = 0; op < operatorCount; ++op)
                        {
                            voice.stage[(size_t) op] = 3;
                            voice.releaseStart[(size_t) op] = voice.envelope[(size_t) op];
                        }
                }
        }
        else if (message.isSustainPedalOn()) sustainDown = true;
        else if (message.isSustainPedalOff())
        {
            sustainDown = false;
            for (auto& voice : voices)
                if (voice.sustained)
                {
                    voice.sustained = false;
                    for (int op = 0; op < operatorCount; ++op)
                    {
                        voice.stage[(size_t) op] = 3;
                        voice.releaseStart[(size_t) op] = voice.envelope[(size_t) op];
                    }
                }
        }
        else if (message.isPitchWheel())
            pitchBend[(size_t) channel] = (float) (message.getPitchWheelValue() - 8192) / 8192.0f;
        else if (message.isChannelPressure())
        {
            channelPressure[(size_t) channel] = (float) message.getChannelPressureValue() / 127.0f;
            for (auto& voice : voices)
                if (voice.channel == message.getChannel()) voice.pressure = channelPressure[(size_t) channel];
        }
        else if (message.isAftertouch())
        {
            for (auto& voice : voices)
                if (voice.note == message.getNoteNumber() && voice.channel == message.getChannel())
                    voice.pressure = (float) message.getAfterTouchValue() / 127.0f;
        }
        else if (message.isAllSoundOff())
        {
            for (auto& voice : voices)
            {
                if (voice.channel != message.getChannel()) continue;
                voice.note = -1;
                voice.keyDown = voice.sustained = false;
            }
            // Shared effects cannot separate channel histories. Clear them only
            // when no other channel still has an active voice.
            if (std::none_of (voices.begin(), voices.end(), [] (const auto& voice) { return voice.note >= 0; }))
            {
                for (auto& line : chorusDelay) std::fill (line.begin(), line.end(), 0.0f);
                for (auto& line : echoDelay) std::fill (line.begin(), line.end(), 0.0f);
                for (auto& line : reverbDelay) std::fill (line.begin(), line.end(), 0.0f);
                filterIc1 = filterIc2 = dcInput = dcOutput = {};
            }
        }
        else if (message.isAllNotesOff())
        {
            for (auto& voice : voices)
            {
                if (voice.channel != message.getChannel()) continue;
                voice.keyDown = false;
                voice.sustained = sustainDown;
                if (voice.sustained) continue;
                for (int op = 0; op < operatorCount; ++op) voice.stage[(size_t) op] = 3;
            }
        }
        else if (message.isController())
        {
            if (message.getControllerNumber() == 1)
                modWheel = (float) message.getControllerValue() / 127.0f;
            else if (message.getControllerNumber() == 11)
                expression = (float) message.getControllerValue() / 127.0f;
            else if (message.getControllerNumber() == 74)
            {
                channelTimbre[(size_t) channel] = (float) message.getControllerValue() / 127.0f;
                for (auto& voice : voices)
                    if (voice.channel == message.getChannel()) voice.timbre = channelTimbre[(size_t) channel];
            }
        }
    }

    float OperatorArcadeProcessor::renderVoice (Voice& voice, const Frame& frame) noexcept
    {
        constexpr int oversampling = 2;
        static constexpr std::array<float, 4> bendRanges {{ 2, 12, 24, 48 }};
        const int channel = juce::jlimit (0, 15, voice.channel - 1);
        const float bend = pitchBend[(size_t) channel]
            * bendRanges[(size_t) juce::jlimit (0, 3, frame.pitchRange)];
        const float fundamental = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
                                * std::pow (2.0f, bend / 12.0f);
        const float oversampledRate = (float) sampleRate * oversampling;
        float finalSample = 0.0f;

        for (int subSample = 0; subSample < oversampling; ++subSample)
        {
            std::array<float, operatorCount> modulation {};
            for (int source = 0; source < operatorCount; ++source)
            {
                const auto& op = frame.operators[(size_t) source];
                if (op.route > 0)
                {
                    const int target = juce::jlimit (0, operatorCount - 1, op.route - 1);
                    const float orbit = 1.0f + frame.motionDepth
                        * (float) std::sin (motionPhase + source * 1.04719755);
                    modulation[(size_t) target] += voice.previous[(size_t) source]
                        * op.amount * orbit * (.35f + frame.brightness * 1.65f);
                }
            }

            std::array<float, operatorCount> current {};
            float outputSample = 0.0f;
            bool active = false;
            for (int index = 0; index < operatorCount; ++index)
            {
                const auto& op = frame.operators[(size_t) index];
                auto& envelope = voice.envelope[(size_t) index];
                auto& stage = voice.stage[(size_t) index];
                const auto coefficient = [&] (float seconds)
                {
                    return 1.0f - std::exp (-6.907755f / (juce::jmax (.0005f, seconds) * oversampledRate));
                };
                if (stage == 1)
                {
                    envelope += (1.0f - envelope) * coefficient (op.attack);
                    if (envelope > .999f) { envelope = 1.0f; stage = 2; }
                }
                else if (stage == 2)
                    envelope += (op.sustain - envelope) * coefficient (op.decay);
                else if (stage == 3)
                {
                    envelope += (0.0f - envelope) * coefficient (op.release);
                    if (envelope < .00004f) { envelope = 0.0f; stage = 0; }
                }
                active |= stage != 0;

                const float frequency = fundamental * op.ratio;
                voice.phase[(size_t) index] += twoPi * frequency / oversampledRate;
                if (voice.phase[(size_t) index] >= twoPi) voice.phase[(size_t) index] -= twoPi;
                const float velocityGain = 1.0f - op.velocity + op.velocity * voice.velocity;
                const float expressiveBrightness = 1.0f + voice.timbre * .32f + voice.pressure * .14f;
                current[(size_t) index] = std::sin ((float) voice.phase[(size_t) index]
                    + juce::jlimit (-18.0f, 18.0f, modulation[(size_t) index] * expressiveBrightness))
                    * envelope * velocityGain;
                const float nyquistFade = juce::jlimit (0.0f, 1.0f,
                    ((float) sampleRate * .48f - frequency) / ((float) sampleRate * .08f));
                outputSample += current[(size_t) index] * op.level * nyquistFade;
            }
            voice.previous = current;
            finalSample += outputSample;
            if (! active)
            {
                voice = {};
                voice.note = -1;
                break;
            }
        }
        return std::tanh (finalSample * .5f * (1.0f + voice.pressure * .12f));
    }

    float OperatorArcadeProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0.0f;
        const float magnitude = std::abs (value);
        if (magnitude <= .985f) return value;
        return std::copysign (.985f + .015f * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), value);
    }

    void OperatorArcadeProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels() > 1;
        float blockPeak = 0.0f;
        std::array<float, operatorCount> operatorMeters {};
        for (int sample = start; sample < start + count; ++sample)
        {
            Frame frame;
            for (int index = 0; index < operatorCount; ++index)
            {
                auto& source = operatorParameters[(size_t) index];
                auto& target = frame.operators[(size_t) index];
                target.ratio = source.smoothers[0].getNextValue();
                target.level = source.smoothers[1].getNextValue();
                target.amount = source.smoothers[2].getNextValue();
                target.attack = source.smoothers[3].getNextValue();
                target.decay = source.smoothers[4].getNextValue();
                target.sustain = source.smoothers[5].getNextValue();
                target.release = source.smoothers[6].getNextValue();
                target.velocity = source.smoothers[7].getNextValue();
                target.route = (int) source.route->load();
            }
            frame.brightness = globalSmoothers[(size_t) brightness].getNextValue();
            frame.motionRate = globalSmoothers[(size_t) motionRate].getNextValue();
            frame.motionDepth = juce::jlimit (0.0f, 1.0f,
                globalSmoothers[(size_t) motionDepth].getNextValue() + modWheel * .55f);
            frame.cutoff = globalSmoothers[(size_t) cutoff].getNextValue();
            frame.resonance = globalSmoothers[(size_t) resonance].getNextValue();
            frame.drive = globalSmoothers[(size_t) drive].getNextValue();
            frame.chorus = globalSmoothers[(size_t) chorus].getNextValue();
            frame.delay = globalSmoothers[(size_t) delay].getNextValue();
            frame.reverb = globalSmoothers[(size_t) reverb].getNextValue();
            frame.width = globalSmoothers[(size_t) width].getNextValue();
            frame.phaseSpread = globalSmoothers[(size_t) phaseSpread].getNextValue();
            frame.output = globalSmoothers[(size_t) output].getNextValue();
            frame.pitchRange = (int) pitchRangeParameter->load();

            float left = 0.0f, right = 0.0f;
            int active = 0;
            for (auto& voice : voices)
            {
                if (voice.note < 0) continue;
                const int note = voice.note;
                const float value = renderVoice (voice, frame);
                if (voice.note < 0) continue;
                ++active;
                const float pan = juce::jlimit (-1.0f, 1.0f, ((float) note - 60.0f) / 42.0f)
                                * frame.width * .72f;
                const float angle = (pan + 1.0f) * pi * .25f;
                left += value * std::cos (angle);
                right += value * std::sin (angle);
                for (int op = 0; op < operatorCount; ++op)
                    operatorMeters[(size_t) op] = juce::jmax (operatorMeters[(size_t) op],
                        std::abs (voice.previous[(size_t) op])
                            * (.18f + .82f * juce::jmax (frame.operators[(size_t) op].level,
                                                         frame.operators[(size_t) op].amount / 12.0f)));
            }
            const float normalise = expression / std::sqrt ((float) juce::jmax (1, active));
            left *= normalise;
            right *= normalise;

            const float driveGain = 1.0f + frame.drive * 6.0f;
            left = std::tanh (left * driveGain) / (1.0f + frame.drive * 1.4f);
            right = std::tanh (right * driveGain) / (1.0f + frame.drive * 1.4f);
            const float actualCutoff = juce::jlimit (80.0f, (float) sampleRate * .44f,
                frame.cutoff * (1.0f + frame.brightness * .12f));
            const float g = std::tan (pi * actualCutoff / (float) sampleRate);
            const float k = 2.0f - frame.resonance * 1.88f;
            const float a1 = 1.0f / (1.0f + g * (g + k));
            std::array<float*, 2> channels {{ &left, &right }};
            for (size_t channel = 0; channel < channels.size(); ++channel)
            {
                const float v3 = *channels[channel] - filterIc2[channel];
                const float v1 = a1 * filterIc1[channel] + a1 * g * v3;
                const float v2 = filterIc2[channel] + g * v1;
                filterIc1[channel] = 2.0f * v1 - filterIc1[channel];
                filterIc2[channel] = 2.0f * v2 - filterIc2[channel];
                *channels[channel] = v2;
            }

            const int chorusSize = (int) chorusDelay[0].size();
            auto chorusRead = [&] (int channel, float delaySamples)
            {
                float read = (float) chorusWrite - delaySamples;
                while (read < 0.0f) read += (float) chorusSize;
                const int a = (int) read, b = (a + 1) % chorusSize;
                const float fraction = read - (float) a;
                return chorusDelay[(size_t) channel][(size_t) a]
                     + (chorusDelay[(size_t) channel][(size_t) b]
                        - chorusDelay[(size_t) channel][(size_t) a]) * fraction;
            };
            const float wetChorusL = chorusRead (0, (9.0f + 2.1f * (float)std::sin(chorusPhase)) * (float)sampleRate * .001f);
            const float wetChorusR = chorusRead (1, (10.7f + 2.5f * (float)std::sin(chorusPhase+2.1)) * (float)sampleRate * .001f);
            chorusDelay[0][(size_t) chorusWrite] = left;
            chorusDelay[1][(size_t) chorusWrite] = right;
            if (++chorusWrite >= chorusSize) chorusWrite = 0;
            left = left * (1.0f - frame.chorus * .28f) + wetChorusL * frame.chorus * .48f;
            right = right * (1.0f - frame.chorus * .28f) + wetChorusR * frame.chorus * .48f;
            chorusPhase += twoPi * .27 / sampleRate;
            if (chorusPhase >= twoPi) chorusPhase -= twoPi;

            const int echoSize = (int) echoDelay[0].size();
            const int echoOffsetL = juce::jlimit (1, echoSize - 1, (int) (sampleRate * .263));
            const int echoOffsetR = juce::jlimit (1, echoSize - 1, (int) (sampleRate * .347));
            const float echoL = echoDelay[0][(size_t) ((echoWrite - echoOffsetL + echoSize) % echoSize)];
            const float echoR = echoDelay[1][(size_t) ((echoWrite - echoOffsetR + echoSize) % echoSize)];
            echoDelay[0][(size_t) echoWrite] = std::tanh (left + echoR * (.18f + frame.delay * .34f));
            echoDelay[1][(size_t) echoWrite] = std::tanh (right + echoL * (.18f + frame.delay * .34f));
            if (++echoWrite >= echoSize) echoWrite = 0;
            left += echoL * frame.delay * .42f;
            right += echoR * frame.delay * .42f;

            const int reverbSize = (int) reverbDelay[0].size();
            const int roomL = juce::jlimit (1, reverbSize - 1, (int) (sampleRate * .071));
            const int roomR = juce::jlimit (1, reverbSize - 1, (int) (sampleRate * .097));
            const float verbL = reverbDelay[0][(size_t) ((reverbWrite - roomL + reverbSize) % reverbSize)];
            const float verbR = reverbDelay[1][(size_t) ((reverbWrite - roomR + reverbSize) % reverbSize)];
            reverbDelay[0][(size_t) reverbWrite] = std::tanh (left + verbR * (.36f + frame.reverb * .28f));
            reverbDelay[1][(size_t) reverbWrite] = std::tanh (right + verbL * (.36f + frame.reverb * .28f));
            if (++reverbWrite >= reverbSize) reverbWrite = 0;
            left += verbL * frame.reverb * .38f;
            right += verbR * frame.reverb * .38f;

            const float mid = (left + right) * .5f;
            const float side = (left - right) * .5f * frame.width;
            const float gain = juce::Decibels::decibelsToGain (frame.output);
            left = (mid + side) * gain;
            right = (mid - side) * gain;
            const float dcLeft = left - dcInput[0] + outputDcCoefficient() * dcOutput[0];
            const float dcRight = right - dcInput[1] + outputDcCoefficient() * dcOutput[1];
            dcInput = { left, right };
            dcOutput = { dcLeft, dcRight };
            left = protect (dcLeft);
            right = protect (dcRight);
            buffer.setSample (0, sample, left);
            if (stereo) buffer.setSample (1, sample, right);
            blockPeak = juce::jmax (blockPeak, juce::jmax (std::abs (left), std::abs (right)));
            if (++scopeDivider >= 8)
            {
                scopeDivider = 0;
                const int write = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((write + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
                uiScope[(size_t) write].store (left);
            }
            uiActiveVoices.store (active);
            motionPhase += twoPi * frame.motionRate / sampleRate;
            if (motionPhase >= twoPi) motionPhase -= twoPi;
        }
        for (size_t index = 0; index < operatorMeters.size(); ++index)
            uiOperatorEnergy[index].store (juce::jmax (operatorMeters[index], uiOperatorEnergy[index].load() * .82f));
        uiOutputLevel.store (juce::jmax (blockPeak, uiOutputLevel.load() * .84f));
        uiMotion.store (.5f + .5f * (float) std::sin (motionPhase));
    }

    void OperatorArcadeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParameters();
        buffer.clear();
        int position = 0;
        for (const auto metadata : midi)
        {
            const int eventPosition = juce::jlimit (position, buffer.getNumSamples(), metadata.samplePosition);
            if (eventPosition > position) processRange (buffer, position, eventPosition - position);
            handleMidi (metadata.getMessage());
            position = eventPosition;
        }
        if (position < buffer.getNumSamples()) processRange (buffer, position, buffer.getNumSamples() - position);
        midi.clear();
        int active = 0;
        for (const auto& voice : voices) active += voice.note >= 0 ? 1 : 0;
        uiActiveVoices.store (active);
    }

    void OperatorArcadeProcessor::mutatePatch()
    {
        const float depth = mutationParameter->load();
        std::uint32_t random = (std::uint32_t) juce::jlimit (1, 9999, (int) seedParameter->load()) * 0x9e3779b9u;
        auto next = [&]()
        {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            return (float) (random & 0xffffu) / 65535.0f;
        };
        auto setReal = [this] (const juce::String& id, float realValue)
        {
            if (auto* parameter = apvts.getParameter (id))
            {
                const auto range = parameter->getNormalisableRange();
                const float clamped = juce::jlimit (range.start, range.end, realValue);
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (clamped));
            }
        };
        static constexpr std::array<float, 16> musicalRatios {{
            .25f,.5f,.75f,1,1.25f,1.5f,2,2.5f,3,4,5,6,7,8,12,16
        }};
        for (int op = 0; op < operatorCount; ++op)
        {
            auto& parameters = operatorParameters[(size_t) op];
            if (parameters.locked->load() > .5f) continue;
            const auto prefix = "op" + juce::String (op + 1);
            const float targetRatio = musicalRatios[(size_t) juce::jlimit (0, 15, (int) (next() * 16.0f))];
            const float level = parameters.level->load() + (next()-parameters.level->load())*depth*.72f;
            const float amount = parameters.amount->load() + (next()*8.0f-parameters.amount->load())*depth;
            const float decayTime = parameters.decay->load() + (.08f+next()*6.0f-parameters.decay->load())*depth;
            const float sustainValue = parameters.sustain->load() + (next()-.2f-parameters.sustain->load())*depth;
            const float releaseTime = parameters.release->load() + (.04f+next()*3.0f-parameters.release->load())*depth;
            const bool reroute = next() < depth;
            const int route = reroute ? juce::jlimit (0, 6, (int) (next() * 7.0f)) : (int) parameters.route->load();

            // The blend lands between musical ratios (1 toward 3 at .35 is 1.7).
            // That only shades a modulator, but a carrier would sound off the
            // note, so a carrier takes the musical ratio nearest in pitch.
            float ratio = parameters.ratio->load() + (targetRatio-parameters.ratio->load())*depth;
            if (route == 0 && depth > 0.0f)
                ratio = *std::min_element (musicalRatios.begin(), musicalRatios.end(), [ratio] (float a, float b)
                {
                    return std::abs (std::log (a / ratio)) < std::abs (std::log (b / ratio));
                });
            setReal (prefix+"Ratio", ratio);
            setReal (prefix+"Level", level);
            setReal (prefix+"Amount", amount);
            setReal (prefix+"Decay", decayTime);
            setReal (prefix+"Sustain", sustainValue);
            setReal (prefix+"Release", releaseTime);
            if (reroute)
                setReal (prefix+"Route", (float) route);
        }
        setReal ("seed", (float) ((int) seedParameter->load() % 9999 + 1));
    }

    juce::AudioProcessorEditor* OperatorArcadeProcessor::createEditor()
    {
        return new OperatorArcadeEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::OperatorArcadeProcessor();
}
#endif
