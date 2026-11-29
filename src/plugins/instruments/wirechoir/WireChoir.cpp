#include "WireChoir.h"
#include "WireChoirEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, WireChoirProcessor::parameterCount> parameterIds {{
            "circuit", "bass16", "cello8", "viola8", "violin4", "brass", "bowNoise", "attack",
            "release", "brightness", "resonance", "ensembleRate", "ensembleDepth", "ensembleSpread",
            "drift", "phaser", "drive", "room", "width", "output", "pitchRange"
        }};
    }

    juce::AudioProcessorValueTreeState::ParameterLayout WireChoirProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "circuit", 1 }, "Circuit",
                    StringArray { "Amber", "Silver", "Velvet" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bass16", 1 }, "Bass 16 Foot",
                    NormalisableRange<float> (0, 1, .001f), .22f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cello8", 1 }, "Cello 8 Foot",
                    NormalisableRange<float> (0, 1, .001f), .68f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "viola8", 1 }, "Viola 8 Foot",
                    NormalisableRange<float> (0, 1, .001f), .54f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "violin4", 1 }, "Violin 4 Foot",
                    NormalisableRange<float> (0, 1, .001f), .28f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "brass", 1 }, "Brass Register",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bowNoise", 1 }, "Bow Noise",
                    NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Attack",
                    NormalisableRange<float> (.003f, 3, .001f, .34f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release",
                    NormalisableRange<float> (.02f, 12, .001f, .34f), 1.8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "brightness", 1 }, "Brightness",
                    NormalisableRange<float> (600, 20000, 1, .35f), 9800));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Resonance",
                    NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "ensembleRate", 1 }, "Ensemble Rate",
                    NormalisableRange<float> (.05f, 3.2f, .001f, .45f), .62f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "ensembleDepth", 1 }, "Ensemble Depth",
                    NormalisableRange<float> (0, 1, .001f), .76f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "ensembleSpread", 1 }, "Ensemble Spread",
                    NormalisableRange<float> (0, 1, .001f), .82f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drift", 1 }, "Divider Drift",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "phaser", 1 }, "Phaser",
                    NormalisableRange<float> (0, 1, .001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Circuit Drive",
                    NormalisableRange<float> (0, 1, .001f), .14f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room",
                    NormalisableRange<float> (0, 1, .001f), .14f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .88f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-30, 6, .1f), -0.1f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "pitchRange", 1 }, "Pitch Bend Range",
                    StringArray { "2 ST", "12 ST", "24 ST", "48 ST" }, 0));
        return result;
    }

    WireChoirProcessor::WireChoirProcessor()
        : PluginBase ("Wire Choir", layout(), Kind::synth)
    {
        tailSeconds = 14.0f;
        for (size_t index = 0; index < parameterPointers.size(); ++index)
            parameterPointers[index] = apvts.getRawParameterValue (parameterIds[index]);
        smoothed.fill (true);
        smoothed[(size_t) circuit] = false;
        smoothed[(size_t) pitchRange] = false;

        static constexpr std::array<const char*, 32> names {{
            "Init Wire Choir", "Amber Strings", "Silver Ensemble", "Velvet Orchestra",
            "Cello Drawer", "Violin Shelf", "Full Register", "Soft Octaves",
            "Seventies Air", "Tape Stringer", "Slow Bloom", "Fast Bow",
            "Wide Dividers", "Mono Chamber", "Worn Capacitors", "Fresh Service",
            "Brass Tabs", "Theatre Stack", "String and Brass", "Low Brass Wire",
            "Phased Violins", "Spinning Cello", "Triple Bucket", "Deep Ensemble",
            "Frozen Choir", "Dusty Hymn", "Glass Wires", "Night Orchestra",
            "Satellite Strings", "Broken Divider", "Endless Section", "Last Light"
        }};
        // Per-program trims keep the factory library near -34 dBFS RMS for the
        // reference audition without erasing the different crest factors.
        static constexpr std::array<float, 32> calibratedOutput {{
            5.0f, 0.5f, -4.0f, 4.9f, 0.8f, -3.8f, 4.9f, 1.1f,
            -4.0f, 5.4f, 1.3f, -3.8f, -6.3f, 1.6f, -3.5f, -6.0f,
            -0.9f, -6.8f, -9.3f, -0.6f, -6.5f, -9.0f, -0.1f, -6.1f,
            -2.9f, 5.1f, 0.0f, -2.6f, 5.4f, 0.3f, -2.2f, 5.6f
        }};
        for (int program = 0; program < 32; ++program)
        {
            const int bank = program / 8;
            const int variation = program % 8;
            const float v = (float) ((program * 29 + 7) % 89) / 88.0f;
            const int selectedCircuit = program == 0 ? 0 : program % 3;
            const float bass = bank == 1 ? .18f + v * .30f : bank == 2 ? .38f + v * .42f : .10f + v * .22f;
            const float cello = bank == 2 ? .42f + v * .38f : .48f + v * .40f;
            const float viola = bank == 0 ? .42f + v * .40f : .24f + v * .48f;
            const float violin = bank == 0 ? .18f + v * .48f : .10f + v * .36f;
            factoryPresets.push_back ({ names[(size_t) program], {
                {"circuit",(float)selectedCircuit},{"bass16",juce::jlimit(0.0f,1.0f,bass)},
                {"cello8",juce::jlimit(0.0f,1.0f,cello)},{"viola8",juce::jlimit(0.0f,1.0f,viola)},
                {"violin4",juce::jlimit(0.0f,1.0f,violin)},
                {"brass",bank==2?.34f+v*.58f:.02f+v*.18f},{"bowNoise",.025f+v*.20f},
                {"attack",bank==3?.7f+v*1.8f:.025f+v*.42f},{"release",.45f+v*(2.2f+bank*1.0f)},
                {"brightness",juce::jlimit(600.0f,20000.0f,5200.0f+v*11600.0f+variation*180.0f)},
                {"resonance",.06f+v*.38f},{"ensembleRate",.28f+v*1.05f},
                {"ensembleDepth",.34f+v*.62f},{"ensembleSpread",.48f+v*.50f},
                {"drift",.03f+v*(bank==3?.48f:.23f)},{"phaser",bank==2?.12f+v*.60f:v*.16f},
                {"drive",.05f+v*(selectedCircuit==0?.24f:.38f)},{"room",.05f+v*.43f},
                {"width",.55f+v*.43f},{"output",calibratedOutput[(size_t)program]},
                {"pitchRange",(float)juce::jmin(3,bank)}
            }});
        }
        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
    }

    void WireChoirProcessor::prepareToPlay (double newSampleRate, int)
    {
        sampleRate = juce::jmax (8000.0, newSampleRate);
        voices = {};
        pitchBend.fill (0.0f);
        channelPressure.fill (0.0f);
        channelTimbre.fill (0.0f);
        sustainDown = false;
        smoothersReady = false;
        expression = 1.0f;
        modWheel = 0.0f;
        ageCounter = 0;
        ensemblePhase = 0.0;
        ensembleWrite = roomWrite = scopeDivider = 0;
        filterIc1 = filterIc2 = dcInput = dcOutput = roomState = {};
        phaserState = {};
        circuitLow = circuitHigh = circuitSoft = {};
        // The voicing's split points: lows below about 250 Hz, highs above
        // about 3 kHz. A new start takes the chosen circuit's voicing at once.
        const auto onePole = [this] (double hz) { return (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * hz / sampleRate)); };
        circuitLowCoefficient = onePole (250.0);
        circuitHighCoefficient = onePole (3000.0);
        circuitSoftCoefficient = onePole (2200.0);   // a further gentle roll-off above about 2 kHz
        circuitEase = (float) (1.0 - std::exp (-1.0 / (0.02 * sampleRate)));
        circuitSettled = false;
        for (auto& channel : ensembleDelay)
            channel.assign ((size_t) std::ceil (sampleRate * .05), 0.0f);
        for (auto& channel : roomDelay)
            channel.assign ((size_t) std::ceil (sampleRate * .17), 0.0f);
        pullParameters();
        for (size_t index = 0; index < smoothers.size(); ++index)
        {
            smoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            smoothers[index].setCurrentAndTargetValue (values[index]);
        }
        smoothersReady = true;
        for (auto& energy : uiKeyEnergy) energy.store (0.0f);
        for (auto& sample : uiScope) sample.store (0.0f);
        for (auto& note : uiVoiceNote) note.store (0);
        for (auto& envelope : uiVoiceEnvelope) envelope.store (0.0f);
        uiLineMs[0].store (10.5f); uiLineMs[1].store (14.2f); uiLineMs[2].store (18.6f); uiLineMs[3].store (18.6f);
        uiScopeWrite.store (0);
    }

    void WireChoirProcessor::pullParameters()
    {
        for (size_t index = 0; index < values.size(); ++index)
        {
            values[index] = parameterPointers[index]->load();
            if (smoothersReady && smoothed[index]) smoothers[index].setTargetValue (values[index]);
        }
        uiCircuit.store ((int) values[(size_t) circuit]);
    }

    WireChoirProcessor::Voice& WireChoirProcessor::allocateVoice()
    {
        for (auto& voice : voices)
            if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    float WireChoirProcessor::polyBlep (float phase, float increment) noexcept
    {
        if (phase < increment)
        {
            const float x = phase / increment;
            return x + x - x * x - 1.0f;
        }
        if (phase > 1.0f - increment)
        {
            const float x = (phase - 1.0f) / increment;
            return x * x + x + x + 1.0f;
        }
        return 0.0f;
    }

    float WireChoirProcessor::noiseSample (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state & 0xffffu) / 32767.5f - 1.0f;
    }

    void WireChoirProcessor::handleMidi (const juce::MidiMessage& message)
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
            voice.noise = 0x9e3779b9u ^ (std::uint32_t) voice.note * 0x85ebca6bu;
            // Notes sharing a pitch class start from a common divider phase.
            const double dividerPhase = (double) (voice.note % 12) * twoPi / 12.0;
            for (size_t oscillator = 0; oscillator < voice.phase.size(); ++oscillator)
                voice.phase[oscillator] = std::fmod (dividerPhase * (double) (oscillator + 1), (double) twoPi);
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
                for (auto& line : ensembleDelay) std::fill (line.begin(), line.end(), 0.0f);
                for (auto& line : roomDelay) std::fill (line.begin(), line.end(), 0.0f);
                filterIc1 = filterIc2 = dcInput = dcOutput = roomState = {}; phaserState = {}; circuitLow = circuitHigh = circuitSoft = {};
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

    float WireChoirProcessor::renderVoice (Voice& voice,
                                            const std::array<float, parameterCount>& p) noexcept
    {
        static constexpr std::array<float, 4> bendRanges {{ 2,12,24,48 }};
        static constexpr std::array<float, 4> registerRatios {{ .5f,1.0f,1.0031f,2.0f }};
        const int channel = juce::jlimit (0,15,voice.channel-1);
        const float bend = pitchBend[(size_t) channel]
            * bendRanges[(size_t) juce::jlimit (0,3,(int)p[(size_t)pitchRange])];
        const float baseFrequency = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
                                  * std::pow (2.0f,bend/12.0f);
        const float driftAmount = p[(size_t) drift] * .0032f;
        const std::array<float,4> registerLevels {{
            p[(size_t)bass16],p[(size_t)cello8],p[(size_t)viola8],p[(size_t)violin4]
        }};
        const float attackCoefficient = 1.0f-std::exp(-6.907755f
            /(juce::jmax(.003f,p[(size_t)attack])*(float)sampleRate));
        if (!voice.releasing) voice.envelope += (1.0f-voice.envelope)*attackCoefficient;
        else
        {
            voice.envelope *= std::exp(-6.907755f
                /(juce::jmax(.02f,p[(size_t)release])*(float)sampleRate));
            if (voice.envelope < .00004f)
            {
                voice = {};
                voice.note = -1;
                return 0.0f;
            }
        }

        float result = 0.0f;
        for (size_t oscillator = 0; oscillator < voice.phase.size(); ++oscillator)
        {
            const float localDrift = 1.0f + driftAmount
                * (float)std::sin(ensemblePhase+(double)voice.note*.17+(double)oscillator*1.39);
            const float frequency = baseFrequency*registerRatios[oscillator]*localDrift;
            float increment = frequency/(float)sampleRate;
            const float nyquistFade = juce::jlimit(0.0f,1.0f,
                ((float)sampleRate*.48f-frequency)/((float)sampleRate*.10f));
            increment = juce::jlimit(.000001f,.49f,increment);
            float phase = (float)(voice.phase[oscillator]/twoPi);
            const float saw = 2.0f*phase-1.0f-polyBlep(phase,increment);
            float pulse = phase < .47f ? 1.0f : -1.0f;
            pulse += polyBlep(phase,increment);
            float secondEdge = phase-.47f;
            if (secondEdge < 0.0f) secondEdge += 1.0f;
            pulse -= polyBlep(secondEdge,increment);
            const float wave = oscillator == 2 ? pulse*.62f+saw*.38f
                : oscillator == 3 ? pulse*.42f+saw*.58f : saw;
            result += wave*registerLevels[oscillator]*nyquistFade;
            voice.phase[oscillator] += twoPi*frequency/sampleRate;
            if (voice.phase[oscillator] >= twoPi) voice.phase[oscillator] -= twoPi;
        }
        const float brassWave = std::tanh(result*(1.4f+p[(size_t)brass]*2.8f));
        result = result*(1.0f-p[(size_t)brass]*.34f)+brassWave*p[(size_t)brass]*.72f;
        result += noiseSample(voice.noise)*p[(size_t)bowNoise]*.045f;
        const float velocityGain = .62f+voice.velocity*.38f;
        const float expressive = 1.0f+voice.pressure*.12f+voice.timbre*.18f;
        return result*voice.envelope*velocityGain*expressive*.18f;
    }

    float WireChoirProcessor::protect (float value) noexcept
    {
        if (!std::isfinite(value)) return 0.0f;
        const float magnitude = std::abs(value);
        if (magnitude <= .985f) return value;
        return std::copysign(.985f+.015f*(1.0f-std::exp(-(magnitude-.985f)*5.0f)),value);
    }

    void WireChoirProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels()>1;
        float blockPeak = 0.0f;
        for (int sample = start; sample < start+count; ++sample)
        {
            std::array<float,parameterCount> p {};
            for (size_t index=0; index<p.size(); ++index)
                p[index]=smoothed[index]?smoothers[index].getNextValue():values[index];
            float dryLeft=0.0f,dryRight=0.0f;
            int active=0;
            for (auto& voice:voices)
            {
                if (voice.note<0) continue;
                const int note=voice.note;
                const float value=renderVoice(voice,p);
                if (voice.note<0) continue;
                ++active;
                const float pan=juce::jlimit(-1.0f,1.0f,((float)note-60.0f)/44.0f)*p[(size_t)width]*.32f;
                const float angle=(pan+1.0f)*pi*.25f;
                dryLeft+=value*std::cos(angle);
                dryRight+=value*std::sin(angle);
            }
            const float normalise=expression/std::sqrt((float)juce::jmax(1,active));
            dryLeft*=normalise;
            dryRight*=normalise;

            const float cutoff=juce::jlimit(80.0f,(float)sampleRate*.44f,
                p[(size_t)brightness]*(1.0f+channelTimbre[0]*.08f));
            const float g=std::tan(pi*cutoff/(float)sampleRate);
            const float k=2.0f-p[(size_t)resonance]*1.86f;
            const float a1=1.0f/(1.0f+g*(g+k));
            std::array<float*,2> dryChannels {{&dryLeft,&dryRight}};
            for (size_t channel=0;channel<dryChannels.size();++channel)
            {
                const float v3=*dryChannels[channel]-filterIc2[channel];
                const float v1=a1*filterIc1[channel]+a1*g*v3;
                const float v2=filterIc2[channel]+g*v1;
                filterIc1[channel]=2.0f*v1-filterIc1[channel];
                filterIc2[channel]=2.0f*v2-filterIc2[channel];
                *dryChannels[channel]=v2;
            }

            const int delaySize=(int)ensembleDelay[0].size();
            auto delayed=[&](int channel,float samples)
            {
                float read=(float)ensembleWrite-samples;
                while(read<0.0f) read+=(float)delaySize;
                const int a=(int)read,b=(a+1)%delaySize;
                const float fraction=read-(float)a;
                return ensembleDelay[(size_t)channel][(size_t)a]
                    +(ensembleDelay[(size_t)channel][(size_t)b]-ensembleDelay[(size_t)channel][(size_t)a])*fraction;
            };
            const float depth=p[(size_t)ensembleDepth]+modWheel*(1.0f-p[(size_t)ensembleDepth])*.6f;
            const float lfoA=(float)std::sin(ensemblePhase);
            const float lfoB=(float)std::sin(ensemblePhase+2.0943951);
            const float lfoC=(float)std::sin(ensemblePhase+4.1887902);
            const float lineA=delayed(0,(10.5f+lfoA*3.1f*depth)*(float)sampleRate*.001f);
            const float lineB=delayed(1,(14.2f+lfoB*4.0f*depth)*(float)sampleRate*.001f);
            const float lineCLeft=delayed(0,(18.6f+lfoC*4.8f*depth)*(float)sampleRate*.001f);
            const float lineCRight=delayed(1,(18.6f-lfoC*4.8f*depth)*(float)sampleRate*.001f);
            ensembleDelay[0][(size_t)ensembleWrite]=dryLeft;
            ensembleDelay[1][(size_t)ensembleWrite]=dryRight;
            if (++ensembleWrite>=delaySize) ensembleWrite=0;
            const float spread=p[(size_t)ensembleSpread];
            float left=dryLeft*.56f+(lineA*.36f+lineB*(.18f-.12f*spread)+lineCLeft*(.24f+.12f*spread))*depth;
            float right=dryRight*.56f+(lineB*.36f+lineA*(.18f-.12f*spread)+lineCRight*(.24f+.12f*spread))*depth;

            const float phaseCoefficient=juce::jlimit(.05f,.88f,
                .18f+.45f*(.5f+.5f*(float)std::sin(ensemblePhase*.37)));
            // Ease the voicing towards the chosen circuit (about 20 ms).
            {
                static constexpr float voicings[3][7] {
                    // low gain, high gain, level, drive, bias, makeup, softening
                    { 1.40f, 0.80f, 1.00f, 1.15f, .060f, 0.86f, 0.30f },   // Amber: warm
                    { 0.82f, 1.70f, 1.00f, 0.95f, .000f, 1.06f, 0.00f },   // Silver: bright
                    { 1.15f, 0.45f, 1.00f, 0.60f, .010f, 1.22f, 1.00f },   // Velvet: soft
                };
                const int chosen=juce::jlimit(0,2,(int)values[(size_t)circuit]);
                const float ease=circuitSettled?circuitEase:1.0f;
                for (size_t i=0;i<circuitNow.size();++i)
                    circuitNow[i]+=ease*(voicings[chosen][i]-circuitNow[i]);
                circuitSettled=true;
            }
            for (size_t channel=0;channel<2;++channel)
            {
                float phased=channel==0?left:right;
                for (size_t stage=0;stage<4;++stage)
                {
                    const float coefficient=juce::jlimit(.03f,.92f,phaseCoefficient+(float)stage*.045f);
                    const float outputSample=-coefficient*phased+phaserState[channel][stage];
                    phaserState[channel][stage]=phased+coefficient*outputSample;
                    phased=outputSample;
                }
                float& destination=channel==0?left:right;
                destination=destination*(1.0f-p[(size_t)phaser]*.48f)+phased*p[(size_t)phaser]*.62f;
                // The circuit's voice. Amber is warm: fuller lows, rounded
                // highs and an uneven, valve-like curve that adds even
                // harmonics. Silver is bright: lifted highs, a lighter low end
                // and a clean, even curve. Velvet is soft: highs rolled well
                // off and the drive eased, so it bites less.
                const float driveGain=1.0f+p[(size_t)drive]*5.5f*circuitNow[3];
                const float bias=circuitNow[4];
                float voiced=(std::tanh((destination+bias)*driveGain)-std::tanh(bias*driveGain))
                    /(1.0f+p[(size_t)drive]*1.25f*circuitNow[3]);
                circuitLow[channel]+=circuitLowCoefficient*(voiced-circuitLow[channel]);
                circuitHigh[channel]+=circuitHighCoefficient*(voiced-circuitHigh[channel]);
                const float lows=circuitLow[channel];
                const float highs=voiced-circuitHigh[channel];
                voiced+=(circuitNow[0]-1.0f)*lows+(circuitNow[1]-1.0f)*highs;
                circuitSoft[channel]+=circuitSoftCoefficient*(voiced-circuitSoft[channel]);
                voiced+=circuitNow[6]*(circuitSoft[channel]-voiced);
                destination=voiced*circuitNow[2]*circuitNow[5];
            }

            const int roomSize=(int)roomDelay[0].size();
            const int roomL=juce::jlimit(1,roomSize-1,(int)(sampleRate*.073));
            const int roomR=juce::jlimit(1,roomSize-1,(int)(sampleRate*.119));
            const float tailL=roomDelay[0][(size_t)((roomWrite-roomL+roomSize)%roomSize)];
            const float tailR=roomDelay[1][(size_t)((roomWrite-roomR+roomSize)%roomSize)];
            roomState[0]+=.05f*(tailL-roomState[0]);
            roomState[1]+=.05f*(tailR-roomState[1]);
            roomDelay[0][(size_t)roomWrite]=std::tanh(left+tailR*(.30f+p[(size_t)room]*.34f));
            roomDelay[1][(size_t)roomWrite]=std::tanh(right+tailL*(.30f+p[(size_t)room]*.34f));
            if (++roomWrite>=roomSize) roomWrite=0;
            left+=tailL*p[(size_t)room]*.42f+roomState[1]*p[(size_t)room]*.08f;
            right+=tailR*p[(size_t)room]*.42f+roomState[0]*p[(size_t)room]*.08f;

            const float mid=(left+right)*.5f;
            const float side=(left-right)*.5f*p[(size_t)width];
            const float gain=juce::Decibels::decibelsToGain(p[(size_t)output]);
            left=(mid+side)*gain;
            right=(mid-side)*gain;
            const float dcLeft=left-dcInput[0]+outputDcCoefficient()*dcOutput[0];
            const float dcRight=right-dcInput[1]+outputDcCoefficient()*dcOutput[1];
            dcInput={left,right};
            dcOutput={dcLeft,dcRight};
            left=protect(dcLeft);
            right=protect(dcRight);
            buffer.setSample(0,sample,left);
            if(stereo) buffer.setSample(1,sample,right);
            blockPeak=juce::jmax(blockPeak,juce::jmax(std::abs(left),std::abs(right)));
            if(++scopeDivider>=8)
            {
                scopeDivider=0;
                const int write = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((write + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
                uiScope[(size_t)write].store(left);
            }
            uiActiveVoices.store(active);
            ensemblePhase+=twoPi*p[(size_t)ensembleRate]/sampleRate;
            if(ensemblePhase>=twoPi) ensemblePhase-=twoPi;
            uiEnsembleA.store(.5f+.5f*lfoA);
            uiEnsembleB.store(.5f+.5f*lfoB);
            uiEnsembleC.store(.5f+.5f*lfoC);
            // Display only: the same delay times the lines above were read at.
            uiLineMs[0].store(10.5f+lfoA*3.1f*depth,std::memory_order_relaxed);
            uiLineMs[1].store(14.2f+lfoB*4.0f*depth,std::memory_order_relaxed);
            uiLineMs[2].store(18.6f+lfoC*4.8f*depth,std::memory_order_relaxed);
            uiLineMs[3].store(18.6f-lfoC*4.8f*depth,std::memory_order_relaxed);
            uiEnsembleDepthNow.store(depth,std::memory_order_relaxed);
        }
        uiOutputLevel.store(juce::jmax(blockPeak,uiOutputLevel.load()*.84f));
    }

    void WireChoirProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParameters();
        buffer.clear();
        int position=0;
        for(const auto metadata:midi)
        {
            const int eventPosition=juce::jlimit(position,buffer.getNumSamples(),metadata.samplePosition);
            if(eventPosition>position) processRange(buffer,position,eventPosition-position);
            handleMidi(metadata.getMessage());
            position=eventPosition;
        }
        if(position<buffer.getNumSamples()) processRange(buffer,position,buffer.getNumSamples()-position);
        midi.clear();
        std::array<float,24> levels {};
        int active=0;
        for(const auto& voice:voices)
            if(voice.note>=0)
            {
                ++active;
                auto& level=levels[(size_t)(voice.note%24)];
                level=juce::jmax(level,voice.envelope);
            }
        uiActiveVoices.store(active);
        for(size_t index=0;index<levels.size();++index) uiKeyEnergy[index].store(levels[index]);
        for(size_t index=0;index<voices.size();++index)
        {
            const auto& voice=voices[index];
            uiVoiceNote[index].store(voice.note>=0?voice.note+1:0,std::memory_order_relaxed);
            uiVoiceEnvelope[index].store(voice.note>=0?juce::jlimit(0.0f,1.0f,voice.envelope):0.0f,
                                         std::memory_order_relaxed);
        }
    }

    juce::AudioProcessorEditor* WireChoirProcessor::createEditor()
    {
        return new WireChoirEditor(*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::WireChoirProcessor();
}
#endif
