#include "BreathEngine.h"
#include "BreathEngineEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, BreathEngineProcessor::parameterCount> parameterIds {{
            "model", "voiceMode", "breath", "embouchure", "reed", "bore", "bell", "turbulence",
            "attack", "release", "overblow", "growl", "vibratoRate", "vibratoDepth", "keyNoise",
            "brightness", "body", "room", "width", "output", "pitchRange"
        }};
        // Fixed level of each excitation model for the same settings, so
        // changing Instrument Model by hand changes the voice, not the volume.
        // Brass and Hybrid came first, set from the median offset over the
        // defaults and every factory program's settings on the audition phrase.
        // The flute, clarinet and sax are set to meet them the same way. Their
        // drive follows what the bore loses, so they track each other closely:
        // the sax stays within about 1 dB of the flute on every program.
        constexpr std::array<float, 5> modelLevelDb {{ -26.6f, -30.5f, -28.2f, -24.2f, -10.8f }};

        // What a project saved before the model levels existed still carries in
        // its Output. Only brass and Hybrid had a surplus then, so this is not
        // modelLevelDb: the flute, clarinet and sax got their levels later,
        // together with a new drive, and their saved Output must not move.
        constexpr std::array<float, 5> savedSurplusDb {{ 0.0f, 0.0f, 0.0f, 24.2f, 10.8f }};

        float modelLevelFor (float modelValue) noexcept
        {
            return modelLevelDb[(size_t) juce::jlimit (0, 4, (int) modelValue)];
        }

        // Saved states carry this once their Output is relative to modelLevelDb.
        constexpr const char* modelLevelsAttribute = "breathModelLevels";
    }

    juce::AudioProcessorValueTreeState::ParameterLayout BreathEngineProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "model", 1 }, "Instrument Model",
                    StringArray { "Flute", "Clarinet", "Sax", "Brass", "Hybrid" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "voiceMode", 1 }, "Voice Mode",
                    StringArray { "Poly", "Mono", "Legato" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "breath", 1 }, "Breath Pressure",
                    NormalisableRange<float> (0, 1, .001f), .68f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "embouchure", 1 }, "Embouchure",
                    NormalisableRange<float> (0, 1, .001f), .52f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "reed", 1 }, "Reed or Lip Tension",
                    NormalisableRange<float> (0, 1, .001f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bore", 1 }, "Bore Shape",
                    NormalisableRange<float> (0, 1, .001f), .55f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bell", 1 }, "Bell Flare",
                    NormalisableRange<float> (0, 1, .001f), .45f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "turbulence", 1 }, "Turbulence",
                    NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Breath Attack",
                    NormalisableRange<float> (.003f, 2.5f, .001f, .35f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Breath Release",
                    NormalisableRange<float> (.02f, 8.0f, .001f, .35f), .52f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "overblow", 1 }, "Overblow",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "growl", 1 }, "Growl",
                    NormalisableRange<float> (0, 1, .001f), .04f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "vibratoRate", 1 }, "Vibrato Rate",
                    NormalisableRange<float> (.1f, 10.0f, .001f, .5f), 5.1f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "vibratoDepth", 1 }, "Vibrato Depth",
                    NormalisableRange<float> (0, 1, .001f), .10f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "keyNoise", 1 }, "Key Noise",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "brightness", 1 }, "Brightness",
                    NormalisableRange<float> (500, 18000, 1, .35f), 9200));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "body", 1 }, "Body Resonance",
                    NormalisableRange<float> (0, 1, .001f), .38f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room",
                    NormalisableRange<float> (0, 1, .001f), .16f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .72f));
        // A new instance peaks at the -12 dBFS the other instruments do. It used
        // to get there on the thump at the start of each flute note, with the
        // tone itself about 10 dB lower.
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-30, 6, .1f), 5.1f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "pitchRange", 1 }, "Pitch Bend Range",
                    StringArray { "2 ST", "12 ST", "24 ST", "48 ST" }, 1));
        return result;
    }

    BreathEngineProcessor::BreathEngineProcessor()
        : PluginBase ("Breath Engine", layout(), Kind::synth)
    {
        tailSeconds = 9.0f;
        for (size_t index = 0; index < parameterPointers.size(); ++index)
            parameterPointers[index] = apvts.getRawParameterValue (parameterIds[index]);
        smoothed.fill (true);
        smoothed[(size_t) model] = false;
        smoothed[(size_t) voiceMode] = false;
        smoothed[(size_t) pitchRange] = false;

        static constexpr std::array<const char*, 32> names {{
            "Init Breath Engine", "Silver Flute", "Air Column", "Bamboo Window", "Piccolo Lift", "Bass Flute Fog",
            "Warm Clarinet", "Chalumeau", "Bright Clarion", "Wooden Keywork", "Reed Chamber", "Contrabass Reed",
            "Velvet Alto", "Tenor Smoke", "Baritone Copper", "Subtone Sax", "Growling Lead", "Breathy Soprano",
            "Soft Flugel", "Open Trumpet", "Muted Brass", "French Bell", "Low Trombone", "Lip Bend",
            "Glass Ocarina", "Copper Pipe", "Overblown Vessel", "Whistle Organ", "Pneumatic Choir",
            "Dusty Workshop", "Storm Tube", "Last Exhale"
        }};
        // Per-program trims that match the factory registrations at -26.5 dBFS
        // RMS on the audition phrase. Each model's fixed level is already
        // removed by modelLevelDb, so these only carry what the registration
        // itself changes; brass and hybrid moved up by exactly that model
        // level and sound as loud as before.
        static constexpr std::array<float, 32> calibratedOutput {{
            1.5f, 1.8f, 1.7f, 1.5f, -2.8f, 1.9f, 1.6f, 2.5f,
            0.8f, 2.0f, -2.0f, 3.5f, 2.1f, 0.4f, 1.1f, 2.8f,
            -2.0f, 4.3f, 0.4f, 1.8f, 0.5f, 3.4f, -1.3f, 2.1f,
            0.0f, 1.0f, 0.0f, 0.1f, 1.5f, 1.6f, 0.3f, 3.9f
        }};
        for (int program = 0; program < 32; ++program)
        {
            const int bank = program < 6 ? 0 : program < 12 ? 1 : program < 18 ? 2 : program < 24 ? 3 : 4;
            const int variation = program % 6;
            const float v = (float) ((program * 37 + 11) % 97) / 96.0f;
            const float dark = (variation == 0 || variation == 5) ? .30f : .0f;
            factoryPresets.push_back ({ names[(size_t) program], {
                {"model",(float)bank},{"voiceMode",(float)(variation==5?1:variation==4?2:0)},
                {"breath",.46f+v*.49f},{"embouchure",.20f+v*.70f},
                {"reed",bank==0?.16f+v*.30f:.30f+v*.62f},{"bore",.20f+v*.72f},
                {"bell",.18f+v*.75f},{"turbulence",.04f+v*(bank==0?.42f:.28f)},
                {"attack",variation==0?.035f:variation==5?.32f+v*.75f:.025f+v*.22f},
                {"release",.22f+v*(variation==5?2.4f:1.05f)},
                {"overblow",variation==2?.34f+v*.55f:.01f+v*.23f},
                {"growl",variation==4?.28f+v*.58f:v*.12f},
                {"vibratoRate",3.7f+v*3.2f},{"vibratoDepth",.02f+v*.28f},
                {"keyNoise",.025f+v*.25f},{"brightness",juce::jlimit(500.0f,18000.0f,12800.0f-dark*17000.0f+v*3400.0f)},
                {"body",.18f+v*.66f},{"room",.04f+v*.40f},{"width",.34f+v*.64f},
                {"output",calibratedOutput[(size_t)program]},
                {"pitchRange",(float)(variation==4?2:1)}
            }});
        }
        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
    }

    void BreathEngineProcessor::prepareToPlay (double newSampleRate, int)
    {
        sampleRate = juce::jmax (8000.0, newSampleRate);
        const size_t delaySize = (size_t) std::ceil (sampleRate / 12.0) + 16;
        for (auto& voice : voices)
        {
            voice = {};
            voice.note = -1;
            voice.delay.assign (delaySize, 0.0f);
        }
        for (auto& line : roomDelay)
            line.assign ((size_t) std::ceil (sampleRate * .19), 0.0f);
        pitchBend.fill (0.0f);
        channelPressure.fill (0.0f);
        channelTimbre.fill (0.0f);
        channelBreath.fill (0.0f);
        sustainDown = smoothersReady = false;
        expression = 1.0f;
        modWheel = 0.0f;
        ageCounter = 0;
        roomWrite = scopeDivider = 0;
        dcInput = dcOutput = roomDamp = {};
        pullParameters();
        for (size_t index = 0; index < smoothers.size(); ++index)
        {
            smoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            smoothers[index].setCurrentAndTargetValue (values[index]);
        }
        modelLevel.reset (sampleRate, .04);
        modelLevel.setCurrentAndTargetValue (modelLevelFor (values[(size_t) model]));
        smoothersReady = true;
        for (auto& sample : uiScope) sample.store (0.0f);
        for (auto& hole : uiHoles) hole.store (0.0f);
        uiScopeWrite.store (0);
    }

    void BreathEngineProcessor::pullParameters()
    {
        for (size_t index = 0; index < values.size(); ++index)
        {
            values[index] = parameterPointers[index]->load();
            if (smoothersReady && smoothed[index]) smoothers[index].setTargetValue (values[index]);
        }
        // Ramped like Output, so a model switch under a held note does not click.
        if (smoothersReady) modelLevel.setTargetValue (modelLevelFor (values[(size_t) model]));
        uiModel.store ((int) values[(size_t) model]);
    }

    BreathEngineProcessor::Voice& BreathEngineProcessor::allocateVoice (int note, int channel)
    {
        const int mode = juce::jlimit (0, 2, (int) values[(size_t) voiceMode]);
        if (mode != 0)
        {
            auto* newest = &voices.front();
            for (auto& voice : voices)
                if (voice.note >= 0 && voice.age >= newest->age) newest = &voice;
            if (newest->note >= 0)
            {
                if (mode == 2)
                {
                    newest->note = note;
                    newest->channel = channel;
                    newest->keyDown = true;
                    newest->sustained = newest->releasing = false;
                    newest->age = ++ageCounter;
                    return *newest;
                }
                newest->releasing = true;
                newest->keyDown = newest->sustained = false;
            }
        }
        for (auto& voice : voices)
            if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    float BreathEngineProcessor::noiseSample (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state & 0xffffu) / 32767.5f - 1.0f;
    }

    float BreathEngineProcessor::interpolatedDelay (const Voice& voice, float samples) noexcept
    {
        const int size = (int) voice.delay.size();
        float read = (float) voice.write - samples;
        while (read < 0.0f) read += (float) size;
        while (read >= (float) size) read -= (float) size;
        const int a = (int) read;
        const int b = (a + 1) % size;
        const float fraction = read - (float) a;
        return voice.delay[(size_t) a]
             + (voice.delay[(size_t) b] - voice.delay[(size_t) a]) * fraction;
    }

    void BreathEngineProcessor::handleMidi (const juce::MidiMessage& message)
    {
        const int channel = juce::jlimit (0, 15, message.getChannel() - 1);
        if (message.isNoteOn())
        {
            auto& voice = allocateVoice (message.getNoteNumber(), message.getChannel());
            const bool legatoReuse = voice.note == message.getNoteNumber() && voice.envelope > .001f;
            if (! legatoReuse)
            {
                auto delay = std::move (voice.delay);
                voice = {};
                voice.delay = std::move (delay);
                std::fill (voice.delay.begin(), voice.delay.end(), 0.0f);
                voice.frequency = (float) juce::MidiMessage::getMidiNoteInHertz (message.getNoteNumber());
            }
            voice.note = message.getNoteNumber();
            voice.channel = message.getChannel();
            voice.velocity = message.getFloatVelocity();
            voice.pressure = channelPressure[(size_t) channel];
            voice.timbre = channelTimbre[(size_t) channel];
            voice.keyDown = true;
            voice.sustained = voice.releasing = false;
            voice.age = ++ageCounter;
            voice.noise = 0x9e3779b9u ^ (std::uint32_t) voice.note * 0x85ebca6bu;
        }
        else if (message.isNoteOff())
        {
            for (auto& voice : voices)
                if (voice.note == message.getNoteNumber() && voice.channel == message.getChannel() && voice.keyDown)
                {
                    voice.keyDown = false;
                    voice.sustained = sustainDown;
                    voice.releasing = ! sustainDown;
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
                    voice.releasing = true;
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
                for (auto& line : roomDelay) std::fill (line.begin(), line.end(), 0.0f);
                dcInput = dcOutput = roomDamp = {};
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
                voice.releasing = true;
            }
        }
        else if (message.isController())
        {
            if (message.getControllerNumber() == 1)
                modWheel = (float) message.getControllerValue() / 127.0f;
            else if (message.getControllerNumber() == 2)
                channelBreath[(size_t) channel] = (float) message.getControllerValue() / 127.0f;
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

    float BreathEngineProcessor::renderVoice (Voice& voice,
                                                const std::array<float, parameterCount>& p) noexcept
    {
        static constexpr std::array<float, 4> bendRanges {{ 2, 12, 24, 48 }};
        const int channel = juce::jlimit (0, 15, voice.channel - 1);
        const int selectedModel = juce::jlimit (0, 4, (int) values[(size_t) model]);
        const float bend = pitchBend[(size_t) channel]
            * bendRanges[(size_t) juce::jlimit (0, 3, (int) values[(size_t) pitchRange])];
        const float vibratoAmount = p[(size_t) vibratoDepth] * (.18f + modWheel * .82f);
        voice.vibratoPhase += twoPi * p[(size_t) vibratoRate] / sampleRate;
        if (voice.vibratoPhase >= twoPi) voice.vibratoPhase -= twoPi;
        const float vibratoSemitones = (float) std::sin (voice.vibratoPhase) * vibratoAmount * .48f;
        const float targetFrequency = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
            * std::pow (2.0f, (bend + vibratoSemitones) / 12.0f);
        const float glide = (int) values[(size_t) voiceMode] == 2 ? .0007f : .035f;
        voice.frequency += (targetFrequency - voice.frequency) * glide;

        const float attackCoefficient = 1.0f - std::exp (-6.907755f
            / (juce::jmax (.003f, p[(size_t) attack]) * (float) sampleRate));
        if (! voice.releasing) voice.envelope += (1.0f - voice.envelope) * attackCoefficient;
        else
        {
            voice.envelope *= std::exp (-6.907755f
                / (juce::jmax (.02f, p[(size_t) release]) * (float) sampleRate));
            if (voice.envelope < .000035f)
            {
                voice.note = -1;
                return 0.0f;
            }
        }

        const float breathTarget = juce::jlimit (0.0f, 1.35f,
            p[(size_t) breath] * (.42f + voice.velocity * .42f)
            + channelBreath[(size_t) channel] * .32f + voice.pressure * .28f);
        voice.breathState += (breathTarget - voice.breathState) * .0018f;
        const float noise = noiseSample (voice.noise);
        const float growlLfo = (float) std::sin (voice.vibratoPhase * .47 + (double) voice.note * .31);
        const float pressure = voice.breathState * (1.0f + p[(size_t) growl] * growlLfo * .32f);
        const float cutoff = juce::jlimit (300.0f, (float) sampleRate * .43f,
            p[(size_t) brightness] * (.72f + p[(size_t) bore] * .44f + voice.timbre * .18f));
        const float filterCoefficient = 1.0f - std::exp (-twoPi * cutoff / (float) sampleRate);
        // Flute, clarinet and sax. Brass and Hybrid keep the bore they were
        // voiced with, where the lip drive alone decides the pitch.
        const bool jetOrReed = selectedModel <= 2;
        // The bore filter delays each trip round the bore a little; shorten the
        // bore by as much, so it still resonates at the written pitch up high.
        const float filterDelay = jetOrReed ? (1.0f - filterCoefficient) / filterCoefficient : 0.0f;
        const float delaySamples = juce::jlimit (2.2f, (float) voice.delay.size() - 3.0f,
                                                (float) sampleRate / juce::jmax (12.0f, voice.frequency)
                                                    - filterDelay);
        float returning = interpolatedDelay (voice, delaySamples);
        if (jetOrReed)
        {
            // A steady breath has a constant part. The bore returns nearly all
            // of it each trip, so it used to build up until the bore saturated
            // and could no longer ring at any pitch. Take it out, well below
            // the note.
            voice.boreOffset += (returning - voice.boreOffset)
                * juce::jmin (.5f, twoPi * .02f * voice.frequency / (float) sampleRate);
            returning -= voice.boreOffset;
        }
        const float emb = juce::jlimit (0.0f, 1.0f, p[(size_t) embouchure] + voice.timbre * .24f);
        const float tension = p[(size_t) reed];
        const float turbulent = noise * p[(size_t) turbulence] * (.025f + pressure * .09f);
        voice.phase += twoPi * voice.frequency / sampleRate;
        if (voice.phase >= twoPi) voice.phase -= twoPi;

        float excitation = 0.0f;
        if (jetOrReed)
        {
            // The jet or reed swings at the written pitch, as the brass lip
            // does, and the returning wave pulls against it. Breath decides how
            // far it swings, so playing harder is brighter as well as louder.
            const float load = returning * (.18f + p[(size_t) bore] * .14f);
            const float swing = .55f + pressure * .75f;
            if (selectedModel == 0)
            {
                // Flute: the jet sweeps across the edge, a little off centre, so
                // the octave is its first overtone. Driven gently to stay close
                // to a sine; the embouchure moves the jet and adds edge.
                const float aim = .60f + (emb - .5f) * .40f;
                const float drive = .80f + emb * .35f;
                excitation = (std::tanh (((float) std::sin (voice.phase) * swing - load + aim + turbulent) * drive)
                              - std::tanh (aim * drive)) * .80f;
            }
            else if (selectedModel == 1)
            {
                // Clarinet: the reed opens and closes evenly, which leaves
                // mostly odd harmonics. A stiffer reed snaps harder.
                excitation = std::tanh (((float) std::sin (voice.phase) * swing - load + turbulent)
                                        * (1.5f + tension * 2.6f + emb * .5f));
            }
            else
            {
                // Sax: the reed shuts faster than it opens, which fills in
                // every harmonic, and more of them the harder it is blown.
                const float lean = .30f + pressure * .55f + emb * .25f;
                const float reed = (float) std::sin (voice.phase + lean * std::sin (voice.phase));
                const float bias = .18f + tension * .22f;
                const float drive = 1.2f + tension * 1.5f;
                excitation = std::tanh ((reed * swing - load + bias + turbulent) * drive)
                           - std::tanh (bias * drive);
            }
        }
        else
        {
            const float pressureDifference = pressure - returning * (.58f + p[(size_t) bore] * .25f);
            const float fluteJet = std::tanh ((pressureDifference + turbulent) * (1.2f + emb * 4.2f))
                                 - pressureDifference * .36f;
            const float reedOpening = juce::jlimit (0.0f, 1.0f,
                1.0f - std::abs (pressureDifference) * (.72f + tension * 2.75f));
            const float saxReed = std::tanh ((pressureDifference * (1.8f + tension * 3.0f) + turbulent) * 1.3f)
                                * (.62f + reedOpening * .42f);
            const float lip = (float) std::sin (voice.phase + returning * (1.0f + emb * 4.0f));
            voice.lipState += (lip - voice.lipState) * (.018f + tension * .028f);
            const float brassLip = std::tanh ((pressure * .72f + voice.lipState * (.40f + tension * .48f)
                                              - returning * .62f + turbulent) * (1.3f + emb * 2.7f));
            excitation = selectedModel == 3 ? brassLip
                       : fluteJet * .34f + saxReed * .32f + brassLip * .34f;
        }
        const float upper = (float) std::sin (voice.phase * (selectedModel == 1 ? 3.0 : 2.0));
        excitation = excitation * (1.0f - p[(size_t) overblow] * .28f)
                   + std::tanh (excitation * 1.8f + upper * pressure * .42f) * p[(size_t) overblow] * .52f;

        voice.boreFilter += (returning - voice.boreFilter) * filterCoefficient;
        const float sustainedFeedback = .918f + p[(size_t) bore] * .052f + p[(size_t) bell] * .018f;
        const float feedback = sustainedFeedback * (.82f + voice.envelope * .18f);
        // The bore returns 92 to 99% of the wave, so a fixed drive would settle
        // anywhere over a 16 dB range and saturate the most resonant ones.
        // Driven by what the bore loses, a more resonant bore rings longer
        // instead of louder and the harmonics stay the exciter's own.
        const float boreDrive = jetOrReed ? (1.0f - sustainedFeedback) * (.45f + pressure * .55f)
                                          : .035f + pressure * .052f;
        const float next = std::tanh (voice.boreFilter * feedback + excitation * boreDrive);
        voice.delay[(size_t) voice.write] = next;
        if (++voice.write >= (int) voice.delay.size()) voice.write = 0;

        const float keyTransient = noise * p[(size_t) keyNoise]
            * juce::jlimit (0.0f, 1.0f, (0.14f - voice.envelope) * 7.15f) * .10f;
        // Audible air around the note: most on the flute, least on the clarinet.
        // Brightness darkens it along with the tone.
        static constexpr std::array<float, 5> airLevel {{ 2.6f, 1.4f, 2.6f, .35f, .35f }};
        voice.air = jetOrReed ? voice.air + (turbulent - voice.air) * filterCoefficient : turbulent;
        float wave = returning * .82f + excitation * .065f
                   + voice.air * airLevel[(size_t) selectedModel] + keyTransient;
        voice.bodyLow += (wave - voice.bodyLow) * (.008f + p[(size_t) body] * .012f);
        voice.bodyHigh += (wave - voice.bodyHigh) * (.08f + p[(size_t) bell] * .12f);
        wave += p[(size_t) body] * (voice.bodyLow * .70f + (wave - voice.bodyHigh) * .24f);
        wave = std::tanh (wave * (1.0f + p[(size_t) bell] * 1.7f))
             / (1.0f + p[(size_t) bell] * .72f);
        // The waveguide deliberately runs at low internal pressure so its
        // feedback remains well inside the stable region. Restore a practical
        // instrument level only after the bore and bell nonlinearities.
        return wave * voice.envelope * (.70f + voice.velocity * .30f) * 4.0f;
    }

    float BreathEngineProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0.0f;
        const float magnitude = std::abs (value);
        if (magnitude <= .985f) return value;
        return std::copysign (.985f + .015f * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), value);
    }

    void BreathEngineProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels() > 1;
        float blockPeak = 0.0f, blockBreath = 0.0f;
        for (int sample = start; sample < start + count; ++sample)
        {
            std::array<float, parameterCount> p {};
            for (size_t index = 0; index < p.size(); ++index)
                p[index] = smoothed[index] ? smoothers[index].getNextValue() : values[index];
            const float sourceLevelDb = modelLevel.getNextValue();
            float left = 0.0f, right = 0.0f;
            int active = 0;
            for (auto& voice : voices)
            {
                if (voice.note < 0) continue;
                const int note = voice.note;
                const float value = renderVoice (voice, p);
                if (voice.note < 0) continue;
                ++active;
                blockBreath = juce::jmax (blockBreath, voice.breathState * voice.envelope);
                const float pan = juce::jlimit (-1.0f, 1.0f, ((float) note - 60.0f) / 42.0f)
                                * p[(size_t) width] * .46f;
                const float angle = (pan + 1.0f) * pi * .25f;
                left += value * std::cos (angle);
                right += value * std::sin (angle);
            }
            const float voiceNormalise = expression / std::sqrt ((float) juce::jmax (1, active));
            left *= voiceNormalise;
            right *= voiceNormalise;

            const int roomSize = (int) roomDelay[0].size();
            const int tapLeft = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .079));
            const int tapRight = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .137));
            const float tailLeft = roomDelay[0][(size_t) ((roomWrite - tapLeft + roomSize) % roomSize)];
            const float tailRight = roomDelay[1][(size_t) ((roomWrite - tapRight + roomSize) % roomSize)];
            roomDamp[0] += (tailLeft - roomDamp[0]) * .12f;
            roomDamp[1] += (tailRight - roomDamp[1]) * .12f;
            const float feedback = .25f + p[(size_t) room] * .46f;
            roomDelay[0][(size_t) roomWrite] = std::tanh (left + roomDamp[1] * feedback);
            roomDelay[1][(size_t) roomWrite] = std::tanh (right + roomDamp[0] * feedback);
            if (++roomWrite >= roomSize) roomWrite = 0;
            left += (tailLeft * .42f + roomDamp[1] * .10f) * p[(size_t) room];
            right += (tailRight * .42f + roomDamp[0] * .10f) * p[(size_t) room];

            const float mid = (left + right) * .5f;
            const float side = (left - right) * .5f * p[(size_t) width];
            // The bore model delivers far less energy than the other bundled
            // instruments, so its factory bank had to sit near the top of the
            // Output range just to be audible: the loudest preset pinned the
            // +6 dB parameter maximum, which left the trim no room and the
            // instrument 5.3 dB below the product reference with no way to
            // close the gap. This makeup sits AFTER the trim, so it moves where
            // the whole range lands without touching the relative calibration
            // between presets that calibratedOutput was built for.
            //
            // It does change existing projects using this instrument: they get
            // 5.3 dB louder. That is the correction - they were quiet by
            // mistake - but it is a real change to saved work, not a no-op.
            static constexpr float internalMakeupDb = 5.3f;
            // The model level is applied here, after the room, rather than per
            // voice: the room's feedback saturates, so earlier it would change
            // how much room each model gets, not just its level.
            const float gain = juce::Decibels::decibelsToGain (
                p[(size_t) output] + internalMakeupDb + sourceLevelDb);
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
        }
        uiBreath.store (juce::jmax (blockBreath, uiBreath.load() * .88f));
        uiBore.store (values[(size_t) bore]);
        uiBell.store (values[(size_t) bell]);
        uiOutput.store (juce::jmax (blockPeak, uiOutput.load() * .84f));
    }

    void BreathEngineProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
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
        std::array<float, 12> holes {};
        for (const auto& voice : voices)
            if (voice.note >= 0)
            {
                ++active;
                holes[(size_t) (voice.note % 12)] = juce::jmax (holes[(size_t) (voice.note % 12)], voice.envelope);
            }
        uiActiveVoices.store (active);
        for (size_t index = 0; index < holes.size(); ++index) uiHoles[index].store (holes[index]);
    }

    juce::AudioProcessorEditor* BreathEngineProcessor::createEditor()
    {
        return new BreathEngineEditor (*this);
    }

    void BreathEngineProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        if (auto xml = createParameterStateXml())
        {
            xml->setAttribute (modelLevelsAttribute, 1);
            copyXmlToBinary (*xml, destination);
        }
    }

    void BreathEngineProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr) return;
        // A project saved before the model levels existed set its Output with
        // the model's surplus still in the signal (brass sat near -23 dB).
        // Move that surplus into Output so the project keeps its loudness, as
        // far as the +6 dB maximum allows.
        if (! xml->hasAttribute (modelLevelsAttribute))
        {
            const auto* modelValue = xml->getChildByAttribute ("id", "model");
            auto* outputValue = xml->getChildByAttribute ("id", "output");
            if (modelValue != nullptr && outputValue != nullptr)
            {
                const double modelIndex = modelValue->getDoubleAttribute ("value");
                const double outputDb = outputValue->getDoubleAttribute ("value");
                if (std::isfinite (modelIndex) && std::isfinite (outputDb))
                    outputValue->setAttribute ("value", juce::jlimit (-30.0, 6.0,
                        outputDb + (double) savedSurplusDb[(size_t) juce::jlimit (0.0, 4.0, modelIndex)]));
            }
            xml->setAttribute (modelLevelsAttribute, 1);
        }
        restoreParameterStateXml (*xml);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::BreathEngineProcessor();
}
#endif
