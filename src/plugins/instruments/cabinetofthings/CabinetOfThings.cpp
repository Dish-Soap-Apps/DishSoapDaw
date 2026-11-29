#include "CabinetOfThings.h"
#include "CabinetOfThingsEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, CabinetOfThingsProcessor::parameterCount> parameterIds {{
            "model", "mallet", "strike", "material", "size", "damping", "body", "buzz", "mechanics",
            "sympathy", "attack", "decay", "release", "velocityCurve", "tone", "drive", "motionRate",
            "motionDepth", "room", "width", "output", "pitchRange"
        }};
    }

    juce::AudioProcessorValueTreeState::ParameterLayout CabinetOfThingsProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "model", 1 }, "Object",
                    StringArray { "Kalimba", "Marimba", "Handpan", "Bell", "Harp", "Prepared" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mallet", 1 }, "Mallet Hardness",
                    NormalisableRange<float> (0, 1, .001f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "strike", 1 }, "Strike Position",
                    NormalisableRange<float> (.03f, .97f, .001f), .36f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "material", 1 }, "Material",
                    NormalisableRange<float> (0, 1, .001f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "size", 1 }, "Object Size",
                    NormalisableRange<float> (0, 1, .001f), .52f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "damping", 1 }, "Damping",
                    NormalisableRange<float> (0, 1, .001f), .34f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "body", 1 }, "Body Resonance",
                    NormalisableRange<float> (0, 1, .001f), .42f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "buzz", 1 }, "Buzz and Rattle",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mechanics", 1 }, "Mechanical Noise",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sympathy", 1 }, "Sympathetic Resonance",
                    NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Exciter Attack",
                    NormalisableRange<float> (.001f, 2, .001f, .32f), .002f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Natural Decay",
                    NormalisableRange<float> (.08f, 20, .001f, .34f), 4.2f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release Damping",
                    NormalisableRange<float> (.015f, 8, .001f, .34f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "velocityCurve", 1 }, "Velocity Curve",
                    NormalisableRange<float> (-1, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone",
                    NormalisableRange<float> (600, 20000, 1, .36f), 15600));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive",
                    NormalisableRange<float> (0, 1, .001f), .10f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionRate", 1 }, "Motion Rate",
                    NormalisableRange<float> (.01f, 8, .001f, .38f), .22f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionDepth", 1 }, "Motion Depth",
                    NormalisableRange<float> (0, 1, .001f), .06f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room",
                    NormalisableRange<float> (0, 1, .001f), .16f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .74f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-30, 6, .1f), -8.4f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "pitchRange", 1 }, "Pitch Bend Range",
                    StringArray { "2 ST", "12 ST", "24 ST", "48 ST" }, 0));
        return result;
    }

    CabinetOfThingsProcessor::CabinetOfThingsProcessor()
        : PluginBase ("Cabinet of Things", layout(), Kind::synth)
    {
        tailSeconds = 12.0f;
        for (size_t index = 0; index < parameterPointers.size(); ++index)
            parameterPointers[index] = apvts.getRawParameterValue (parameterIds[index]);
        smoothed.fill (true);
        smoothed[(size_t) model] = false;
        smoothed[(size_t) pitchRange] = false;

        static constexpr std::array<const char*, 32> names {{
            "Init Kalimba", "Teak Thumb", "Tin Can Kalimba", "Moon Lamellae", "Velvet Kalimba",
            "Rosewood Marimba", "Soft Bar", "Bright Mallets", "Bass Marimba", "Toy Orchestra",
            "Glass Xylophone", "Bronze Handpan", "Deep Ding", "Halo Tones", "Muted Pan", "Orbit Pan",
            "Clock Bell", "Temple Bronze", "Crystal Bell", "Iron Chimes", "Music Box Bell",
            "Nylon Harp", "Wire Harp", "Dusty Zither", "Glass Strings", "Harmonic Rain",
            "Prepared Drawer", "Screws and Springs", "Rubber Mallets", "Kitchen Constellation",
            "Haunted Cabinet", "Everything Sings"
        }};
        static constexpr std::array<int, 32> models {{
            0,0,0,0,0, 1,1,1,1,1,1, 2,2,2,2,2, 3,3,3,3,3, 4,4,4,4,4, 5,5,5,5,5,5
        }};

        for (int program = 0; program < 32; ++program)
        {
            const int object = models[(size_t) program];
            const float variant = (float) ((program * 37 + object * 11) % 97) / 96.0f;
            const float brightFamily = object == 3 || object == 4 ? 1.0f : object == 5 ? .78f : .58f;
            const float naturalDecay = object == 3 ? 7.5f + variant * 8.0f
                : object == 4 ? 4.5f + variant * 7.0f
                : object == 2 ? 3.4f + variant * 5.0f
                : .9f + variant * 4.2f;
            factoryPresets.push_back ({ names[(size_t) program], {
                {"model",(float)object},{"mallet",juce::jlimit(0.0f,1.0f,.18f+variant*.76f)},
                {"strike",.12f+std::fmod(variant*.73f+(float)object*.09f,.78f)},
                {"material",juce::jlimit(0.0f,1.0f,.16f+brightFamily*.38f+variant*.34f)},
                {"size",juce::jlimit(0.0f,1.0f,.25f+variant*.58f)},
                {"damping",juce::jlimit(0.0f,1.0f,.12f+(1.0f-variant)*.54f+(object==5?.14f:0.0f))},
                {"body",juce::jlimit(0.0f,1.0f,.24f+variant*.48f)},
                {"buzz",object==5?.32f+variant*.60f:object==0?.04f+variant*.18f:.02f+variant*.10f},
                {"mechanics",object==5?.38f+variant*.48f:.04f+variant*.20f},
                {"sympathy",juce::jlimit(0.0f,1.0f,.08f+variant*.54f+(object==4?.16f:0.0f))},
                {"attack",object==4?.003f+variant*.09f:.001f+variant*.012f},
                {"decay",naturalDecay},{"release",.10f+variant*1.7f},
                {"velocityCurve",-.28f+variant*.72f},
                {"tone",juce::jlimit(600.0f,20000.0f,6500.0f+brightFamily*6500.0f+variant*6500.0f)},
                {"drive",object==5?.22f+variant*.55f:.04f+variant*.24f},
                {"motionRate",.05f+variant*1.4f},{"motionDepth",variant*.24f},
                {"room",.06f+variant*.40f},{"width",.48f+variant*.50f},
                {"output",-14.0f},{"pitchRange",(float)juce::jmin(3,program/10)}
            }});
        }
        // Loudness-normalised against the production audition phrase. The
        // 0.1 dB output interval intentionally defines the residual tolerance.
        static constexpr std::array<float, 32> calibratedOutput {{
            0.0f, -11.2f, -15.4f, -6.0f, -13.3f, -1.4f, -9.4f, -11.7f,
            -5.6f, -10.9f, -10.3f, -15.8f, -14.8f, -14.0f, -16.3f, -19.0f,
            -18.3f, -20.6f, -17.5f, -18.2f, -22.0f, -13.0f, -18.5f, -13.9f,
            -13.4f, -20.7f, -15.7f, -21.6f, -14.0f, -18.8f, -10.9f, -14.3f
        }};
        for (size_t presetIndex = 0; presetIndex < factoryPresets.size(); ++presetIndex)
            for (auto& value : factoryPresets[presetIndex].values)
                if (value.first == "output") value.second = calibratedOutput[presetIndex];
        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
    }

    void CabinetOfThingsProcessor::prepareToPlay (double newSampleRate, int)
    {
        sampleRate = juce::jmax (8000.0, newSampleRate);
        voices = {};
        pitchBend.fill (0.0f);
        channelPressure.fill (0.0f);
        channelTimbre.fill (0.0f);
        sustainDown = false;
        expression = 1.0f;
        modWheel = 0.0f;
        ageCounter = 0;
        motionPhase = 0.0;
        roomWrite = scopeDivider = 0;
        toneState = bodyLow = bodyBand = dcInput = dcOutput = roomState = {};
        for (auto& channel : roomDelay)
            channel.assign ((size_t) std::ceil (sampleRate * .19), 0.0f);
        smoothersReady = false;
        pullParameters();
        for (size_t index = 0; index < smoothers.size(); ++index)
        {
            smoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            smoothers[index].setCurrentAndTargetValue (values[index]);
        }
        smoothersReady = true;
        for (auto& energy : uiObjectEnergy) energy.store (0.0f);
        for (auto& sample : uiScope) sample.store (0.0f);
        uiScopeWrite.store (0);
    }

    void CabinetOfThingsProcessor::pullParameters()
    {
        for (size_t index = 0; index < values.size(); ++index)
        {
            values[index] = parameterPointers[index]->load();
            if (smoothersReady && smoothed[index]) smoothers[index].setTargetValue (values[index]);
        }
        uiModel.store ((int) values[(size_t) model]);
    }

    CabinetOfThingsProcessor::Voice& CabinetOfThingsProcessor::allocateVoice()
    {
        for (auto& voice : voices)
            if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    float CabinetOfThingsProcessor::noiseSample (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state & 0xffffu) / 32767.5f - 1.0f;
    }

    void CabinetOfThingsProcessor::handleMidi (const juce::MidiMessage& message)
    {
        const int channel = juce::jlimit (0, 15, message.getChannel() - 1);
        if (message.isNoteOn())
        {
            auto& voice = allocateVoice();
            voice = {};
            voice.note = message.getNoteNumber();
            voice.channel = message.getChannel();
            voice.objectModel = juce::jlimit (0, 5, (int) values[(size_t) model]);
            voice.velocity = message.getFloatVelocity();
            voice.pressure = channelPressure[(size_t) channel];
            voice.timbre = channelTimbre[(size_t) channel];
            voice.keyDown = true;
            voice.age = ++ageCounter;
            voice.noise = 0x9e3779b9u ^ (std::uint32_t) voice.note * 0x85ebca6bu
                                            ^ (std::uint32_t) voice.age;
            const float curve = values[(size_t) velocityCurve];
            const float shapedVelocity = std::pow (juce::jmax (.001f, voice.velocity),
                                                   std::pow (2.0f, -curve * 1.4f));
            const float hard = values[(size_t) mallet];
            const float hit = values[(size_t) strike];
            for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex)
            {
                const float order = (float) modeIndex + 1.0f;
                const float node = .18f + .82f * std::abs (std::sin (pi * order * hit));
                voice.envelope[(size_t) modeIndex] = shapedVelocity * node
                    * std::exp (-(float) modeIndex * (2.25f - hard * 1.7f) / 7.0f);
                voice.phase[(size_t) modeIndex] = std::fmod (
                    (double) voice.note * (double) (modeIndex + 2) * .137
                    + (double) voice.objectModel * .31, (double) twoPi);
            }
            voice.strikeEnvelope = .34f + shapedVelocity * .66f;
        }
        else if (message.isNoteOff())
        {
            for (auto& voice : voices)
                if (voice.note == message.getNoteNumber() && voice.channel == message.getChannel() && voice.keyDown)
                {
                    voice.keyDown = false;
                    voice.sustained = sustainDown;
                    voice.releasing = ! sustainDown;
                    if (voice.releasing) voice.releaseNoise = .25f + voice.velocity * .75f;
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
                    voice.releaseNoise = .25f + voice.velocity * .75f;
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
                toneState = bodyLow = bodyBand = dcInput = dcOutput = roomState = {};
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
                voice.releaseNoise = .4f;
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

    float CabinetOfThingsProcessor::renderVoice (Voice& voice,
                                                  const std::array<float, parameterCount>& p) noexcept
    {
        static constexpr std::array<std::array<float, modeCount>, 6> ratios {{
            {{1.0f,2.756f,5.404f,8.933f,13.34f,18.64f,24.84f,31.9f}},
            {{1.0f,3.984f,9.12f,16.18f,25.2f,36.1f,48.8f,63.3f}},
            {{1.0f,2.01f,2.98f,4.07f,5.11f,6.23f,7.48f,8.79f}},
            {{1.0f,2.32f,2.91f,4.25f,5.54f,6.79f,8.93f,11.03f}},
            {{1.0f,2.0f,3.0f,4.0f,5.0f,6.0f,7.0f,8.0f}},
            {{1.0f,1.47f,2.11f,3.36f,4.92f,7.18f,9.73f,13.27f}}
        }};
        static constexpr std::array<std::array<float, modeCount>, 6> levels {{
            {{1,.53f,.35f,.25f,.18f,.13f,.09f,.06f}},
            {{1,.38f,.22f,.15f,.105f,.075f,.05f,.035f}},
            {{1,.62f,.43f,.31f,.23f,.17f,.12f,.09f}},
            {{1,.72f,.61f,.48f,.36f,.28f,.20f,.15f}},
            {{1,.56f,.38f,.27f,.20f,.15f,.11f,.08f}},
            {{1,.68f,.51f,.39f,.31f,.24f,.19f,.15f}}
        }};
        static constexpr std::array<float, 6> decayScale {{ .58f,.43f,.86f,1.36f,1.0f,.68f }};
        static constexpr std::array<float, 4> bendRanges {{ 2,12,24,48 }};
        constexpr int oversampling = 2;
        const int object = juce::jlimit (0, 5, voice.objectModel);
        const int channel = juce::jlimit (0, 15, voice.channel - 1);
        const float bend = pitchBend[(size_t) channel]
            * bendRanges[(size_t) juce::jlimit (0, 3, (int) p[(size_t) pitchRange])];
        const float fundamental = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
                                * std::pow (2.0f, bend / 12.0f);
        const float renderRate = (float) sampleRate * (float) oversampling;
        const float hard = juce::jlimit (0.0f, 1.0f, p[(size_t) mallet] + voice.timbre * .20f);
        const float materialAmount = juce::jlimit (0.0f, 1.0f, p[(size_t) material] + voice.pressure * .12f);
        const float motionAmount = juce::jlimit (0.0f, 1.0f,
            p[(size_t) motionDepth] + modWheel * .55f);
        float result = 0.0f;
        float remaining = 0.0f;

        // Nothing a mode's pitch, decay or level depends on changes between
        // the two oversampled steps of one output sample, so it is worked out
        // once for both; and the decay rates, which cost an exp() each, only
        // when a setting has moved. The numbers are the same as computing
        // them at every step: this is the instrument's whole processor cost.
        const float attackCoefficient = 1.0f - std::exp (-6.907755f
            / (juce::jmax (.001f, p[(size_t) attack]) * renderRate));
        const float stiffness = object == 4 ? .00022f : object == 2 ? .0007f : .0018f;
        std::array<float, modeCount> phaseStep, decayFactor, modeLevel;
        std::array<bool, modeCount> buzzes;
        for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex)
        {
            const auto mode = (size_t) modeIndex;
            const float order = (float) modeIndex;
            const float ratio = ratios[(size_t) object][mode]
                * (1.0f + materialAmount * stiffness * order * order);
            // With no motion the drift is exactly 1, without the sine.
            const float drift = juce::exactlyEqual (motionAmount, 0.0f) ? 1.0f
                : 1.0f + motionAmount * .0022f
                    * (float) std::sin (motionPhase + (double) modeIndex * .73);
            const float frequency = fundamental * ratio * drift;
            phaseStep[mode] = twoPi * frequency / renderRate;

            float seconds = p[(size_t) decay] * decayScale[(size_t) object]
                * (.58f + p[(size_t) size] * .92f)
                / (1.0f + order * (.16f + p[(size_t) damping] * .46f));
            if (voice.releasing)
                seconds = p[(size_t) release] / (1.0f + order * .19f);
            if (! juce::exactlyEqual (seconds, voice.decaySeconds[mode]))
            {
                voice.decaySeconds[mode] = seconds;
                voice.decayFactor[mode] = std::exp (-6.907755f
                    / (juce::jmax (.004f, seconds) * renderRate));
            }
            decayFactor[mode] = voice.decayFactor[mode];

            const float nyquistFade = juce::jlimit (0.0f, 1.0f,
                ((float) sampleRate * .48f - frequency) / ((float) sampleRate * .10f));
            modeLevel[mode] = levels[(size_t) object][mode] * nyquistFade;
            buzzes[mode] = object == 5 && modeIndex > 1;
        }
        const float buzzShape = 1.0f + p[(size_t) buzz] * 2.5f;
        const float strikeTime = .0012f + (1.0f - hard) * .019f;
        const float strikeFactor = std::exp (-1.0f / (strikeTime * renderRate));
        const float releaseNoiseFactor = std::exp (-1.0f / (.021f * renderRate));
        const float buzzDrive = p[(size_t) buzz] * (object == 5 ? 3.8f : 1.4f);

        for (int subSample = 0; subSample < oversampling; ++subSample)
        {
            voice.attackEnvelope += (1.0f - voice.attackEnvelope) * attackCoefficient;
            float modal = 0.0f;
            for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex)
            {
                const auto mode = (size_t) modeIndex;
                voice.phase[mode] += phaseStep[mode];
                if (voice.phase[mode] >= twoPi)
                    voice.phase[mode] -= twoPi;

                voice.envelope[mode] *= decayFactor[mode];
                remaining += voice.envelope[mode];
                float oscillator = (float) std::sin (voice.phase[mode]);
                if (buzzes[mode])
                    oscillator = std::tanh (oscillator * buzzShape);
                modal += oscillator * voice.envelope[mode] * modeLevel[mode];
            }

            voice.strikeEnvelope *= strikeFactor;
            voice.releaseNoise *= releaseNoiseFactor;
            const float noise = noiseSample (voice.noise);
            const float transient = noise
                * (voice.strikeEnvelope * p[(size_t) mechanics] * (.25f + hard * .75f)
                   + voice.releaseNoise * p[(size_t) mechanics] * .32f);
            const float rattle = noise * voice.strikeEnvelope * p[(size_t) buzz] * .16f;
            modal = modal * voice.attackEnvelope + transient * .24f + rattle;
            modal = modal * (1.0f - p[(size_t) buzz] * .22f)
                  + std::tanh (modal * (1.0f + buzzDrive)) / (1.0f + buzzDrive * .45f)
                    * p[(size_t) buzz] * .72f;
            result += modal;
        }
        result *= .5f * (.16f + voice.velocity * .34f) * (1.0f + voice.pressure * .16f);
        if (remaining < .000035f && voice.strikeEnvelope < .000035f && voice.releaseNoise < .000035f)
        {
            voice = {};
            voice.note = -1;
        }
        return result;
    }

    float CabinetOfThingsProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0.0f;
        const float magnitude = std::abs (value);
        if (magnitude <= .985f) return value;
        return std::copysign (.985f + .015f * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), value);
    }

    void CabinetOfThingsProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels() > 1;
        float blockPeak = 0.0f, strikeMeter = 0.0f, modesMeter = 0.0f, roomMeter = 0.0f;
        for (int sample = start; sample < start + count; ++sample)
        {
            std::array<float, parameterCount> p {};
            for (size_t index = 0; index < p.size(); ++index)
                p[index] = smoothed[index] ? smoothers[index].getNextValue() : values[index];

            float left = 0.0f, right = 0.0f;
            int active = 0;
            for (auto& voice : voices)
            {
                if (voice.note < 0) continue;
                const int note = voice.note;
                const float voiceSample = renderVoice (voice, p);
                if (voice.note < 0) continue;
                ++active;
                strikeMeter = juce::jmax (strikeMeter, voice.strikeEnvelope);
                const float pan = juce::jlimit (-1.0f, 1.0f, ((float) note - 60.0f) / 39.0f)
                                * p[(size_t) width] * .74f;
                const float angle = (pan + 1.0f) * pi * .25f;
                left += voiceSample * std::cos (angle);
                right += voiceSample * std::sin (angle);
            }
            const float normalise = expression / std::sqrt ((float) juce::jmax (1, active));
            left *= normalise;
            right *= normalise;
            modesMeter = juce::jmax (modesMeter, juce::jmax (std::abs (left), std::abs (right)));

            const float driveGain = 1.0f + p[(size_t) drive] * 5.0f;
            left = std::tanh (left * driveGain) / (1.0f + p[(size_t) drive] * 1.2f);
            right = std::tanh (right * driveGain) / (1.0f + p[(size_t) drive] * 1.2f);

            const int currentModel = juce::jlimit (0, 5, (int) values[(size_t) model]);
            static constexpr std::array<float, 6> bodyCentres {{ 310,230,420,680,260,510 }};
            const float bodyFrequency = bodyCentres[(size_t) currentModel]
                * (.70f + p[(size_t) size] * .72f);
            const float g = std::tan (pi * juce::jmin (bodyFrequency, (float) sampleRate * .42f)
                                      / (float) sampleRate);
            const float k = 1.65f - p[(size_t) body] * 1.18f;
            const float a1 = 1.0f / (1.0f + g * (g + k));
            std::array<float*, 2> channels {{ &left, &right }};
            for (size_t channel = 0; channel < channels.size(); ++channel)
            {
                const float dry = *channels[channel];
                const float v3 = dry - bodyLow[channel];
                const float v1 = a1 * bodyBand[channel] + a1 * g * v3;
                const float v2 = bodyLow[channel] + g * v1;
                bodyBand[channel] = 2.0f * v1 - bodyBand[channel];
                bodyLow[channel] = 2.0f * v2 - bodyLow[channel];
                *channels[channel] = dry * (1.0f - p[(size_t) body] * .18f)
                    + (v2 + v1 * .52f) * p[(size_t) body] * .72f;
                const float toneCoefficient = 1.0f - std::exp (-twoPi * p[(size_t) tone]
                                                               / (float) sampleRate);
                toneState[channel] += toneCoefficient * (*channels[channel] - toneState[channel]);
                *channels[channel] = toneState[channel];
            }

            const int roomSize = (int) roomDelay[0].size();
            const int delayL = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .079));
            const int delayR = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .127));
            const float tailL = roomDelay[0][(size_t) ((roomWrite - delayL + roomSize) % roomSize)];
            const float tailR = roomDelay[1][(size_t) ((roomWrite - delayR + roomSize) % roomSize)];
            const float feedback = .27f + p[(size_t) room] * .38f;
            roomState[0] += .045f * (tailL - roomState[0]);
            roomState[1] += .045f * (tailR - roomState[1]);
            roomDelay[0][(size_t) roomWrite] = std::tanh (left + tailR * feedback);
            roomDelay[1][(size_t) roomWrite] = std::tanh (right + tailL * feedback);
            if (++roomWrite >= roomSize) roomWrite = 0;
            const float roomLeft = tailL * p[(size_t) room] * .44f + roomState[1] * p[(size_t) sympathy] * .13f;
            const float roomRight = tailR * p[(size_t) room] * .44f + roomState[0] * p[(size_t) sympathy] * .13f;
            left += roomLeft;
            right += roomRight;

            const float mid = (left + right) * .5f;
            const float side = (left - right) * .5f * p[(size_t) width];
            const float gain = juce::Decibels::decibelsToGain (p[(size_t) output]);
            // For the ROOM meter only: the room's share at the level it leaves at.
            roomMeter = juce::jmax (roomMeter, juce::jmax (std::abs (roomLeft), std::abs (roomRight)) * gain);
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
            motionPhase += twoPi * p[(size_t) motionRate] / sampleRate;
            if (motionPhase >= twoPi) motionPhase -= twoPi;
        }
        uiStrike.store (juce::jmax (strikeMeter, uiStrike.load (std::memory_order_relaxed) * .84f),
                        std::memory_order_relaxed);
        uiModes.store (juce::jmax (modesMeter, uiModes.load (std::memory_order_relaxed) * .84f),
                       std::memory_order_relaxed);
        uiRoom.store (juce::jmax (roomMeter, uiRoom.load (std::memory_order_relaxed) * .84f),
                      std::memory_order_relaxed);
        uiOutputLevel.store (juce::jmax (blockPeak, uiOutputLevel.load() * .84f));
    }

    void CabinetOfThingsProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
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

        std::array<float, 18> objectLevels {};
        int active = 0;
        for (const auto& voice : voices)
            if (voice.note >= 0)
            {
                ++active;
                float energy = voice.strikeEnvelope;
                for (float envelope : voice.envelope) energy += envelope * .16f;
                auto& level = objectLevels[(size_t) (voice.note % 18)];
                level = juce::jmax (level, juce::jlimit (0.0f, 1.0f, energy * .42f));
            }
        uiActiveVoices.store (active);
        for (size_t index = 0; index < objectLevels.size(); ++index)
            uiObjectEnergy[index].store (objectLevels[index]);
    }

    juce::AudioProcessorEditor* CabinetOfThingsProcessor::createEditor()
    {
        return new CabinetOfThingsEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::CabinetOfThingsProcessor();
}
#endif
