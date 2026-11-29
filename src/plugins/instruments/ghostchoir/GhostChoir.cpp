#include "GhostChoir.h"
#include "GhostChoirEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, GhostChoirProcessor::parameterCount> parameterIds {{
            "source", "section", "vowelStart", "vowelEnd", "travel", "motionRate", "motionDepth",
            "breath", "throat", "formantShift", "brightness", "attack", "release", "vibratoRate",
            "vibratoDepth", "drift", "consonant", "shimmer", "room", "width", "output", "pitchRange"
        }};
        constexpr std::array<std::array<float, 5>, 5> vowelFrequencies {{
            std::array<float,5>{800,1150,2900,3900,4950},
            std::array<float,5>{400,1600,2700,3300,4950},
            std::array<float,5>{350,1700,2700,3700,4950},
            std::array<float,5>{450,800,2830,3800,4950},
            std::array<float,5>{325,700,2530,3500,4950}
        }};
        constexpr std::array<std::array<float, 5>, 5> vowelGains {{
            std::array<float,5>{1.0f,.58f,.30f,.16f,.08f},
            std::array<float,5>{1.0f,.62f,.32f,.15f,.07f},
            std::array<float,5>{1.0f,.52f,.24f,.13f,.06f},
            std::array<float,5>{1.0f,.66f,.26f,.13f,.06f},
            std::array<float,5>{1.0f,.72f,.22f,.11f,.05f}
        }};
    }

    juce::AudioProcessorValueTreeState::ParameterLayout GhostChoirProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "source", 1 }, "Voice Source",
                    StringArray { "Choir", "Whisper", "Hybrid" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "section", 1 }, "Section Size",
                    StringArray { "Solo", "Duo", "Quartet", "Octet" }, 2));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "vowelStart", 1 }, "Vowel Start",
                    StringArray { "A", "E", "I", "O", "U" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "vowelEnd", 1 }, "Vowel End",
                    StringArray { "A", "E", "I", "O", "U" }, 4));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "travel", 1 }, "Vowel Travel",
                    NormalisableRange<float> (0, 1, .001f), .28f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionRate", 1 }, "Vowel Motion Rate",
                    NormalisableRange<float> (.02f, 4.0f, .001f, .42f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionDepth", 1 }, "Vowel Motion Depth",
                    NormalisableRange<float> (0, 1, .001f), .22f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "breath", 1 }, "Breath",
                    NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "throat", 1 }, "Throat",
                    NormalisableRange<float> (0, 1, .001f), .52f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "formantShift", 1 }, "Formant Shift",
                    NormalisableRange<float> (-12, 12, .01f), 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "brightness", 1 }, "Brightness",
                    NormalisableRange<float> (0, 1, .001f), .55f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Attack",
                    NormalisableRange<float> (.003f, 5.0f, .001f, .34f), .28f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release",
                    NormalisableRange<float> (.02f, 12.0f, .001f, .34f), 1.8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "vibratoRate", 1 }, "Vibrato Rate",
                    NormalisableRange<float> (.1f, 9.0f, .001f, .5f), 4.8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "vibratoDepth", 1 }, "Vibrato Depth",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drift", 1 }, "Singer Drift",
                    NormalisableRange<float> (0, 1, .001f), .16f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "consonant", 1 }, "Consonant",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "shimmer", 1 }, "Shimmer",
                    NormalisableRange<float> (0, 1, .001f), .10f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Crypt Space",
                    NormalisableRange<float> (0, 1, .001f), .24f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .82f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-30, 6, .1f), -18.8f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "pitchRange", 1 }, "Pitch Bend Range",
                    StringArray { "2 ST", "12 ST", "24 ST", "48 ST" }, 0));
        return result;
    }

    GhostChoirProcessor::GhostChoirProcessor()
        : PluginBase ("Ghost Choir", layout(), Kind::synth)
    {
        tailSeconds = 14.0f;
        for (size_t index = 0; index < parameterPointers.size(); ++index)
            parameterPointers[index] = apvts.getRawParameterValue (parameterIds[index]);
        smoothed.fill (true);
        for (auto index : { source, section, vowelStart, vowelEnd, pitchRange }) smoothed[(size_t) index] = false;

        static constexpr std::array<const char*, 32> names {{
            "Init Ghost Choir", "Cathedral Aah", "Velvet Ooh", "Chamber Eeh", "Glass Iih", "Open Vowels",
            "Boys Gallery", "Low Monks", "Distant Sopranos", "Small Ensemble", "Wide Chorus", "Vowel Wheel",
            "Whisper A", "Whisper E", "Whisper I", "Whisper O", "Whisper U", "Breath Constellation",
            "Half Seen Choir", "Spectral Chapel", "Shifting Faces", "Frozen Mouths", "Shimmering Alto",
            "Formant Tide", "Night Procession", "Dust Voices", "Radio Spirits", "Hollow Crowd",
            "Celestial Vowels", "Undercrypt", "Endless Amen", "Last Apparition"
        }};
        static constexpr std::array<float, 32> calibratedOutput {{
            -18.4f, -17.6f, -17.4f, -20.0f, -16.8f, -17.7f, -14.0f, -16.5f,
            -15.7f, -19.0f, -20.0f, -13.0f, -7.2f, -8.9f, -13.8f, -7.6f,
            -11.9f, -7.1f, -11.4f, -13.7f, -12.3f, -11.4f, -11.0f, -10.8f,
            -12.5f, -14.9f, -11.9f, -11.8f, -18.3f, -11.3f, -12.5f, -11.2f
        }};
        for (int program = 0; program < 32; ++program)
        {
            const int bank = program < 12 ? 0 : program < 18 ? 1 : 2;
            const int variation = program % 6;
            const float v = (float) ((program * 41 + 13) % 101) / 100.0f;
            const int start = variation % 5;
            const int end = (start + 1 + program / 6) % 5;
            factoryPresets.push_back ({ names[(size_t) program], {
                {"source",(float)bank},{"section",(float)(variation==3?1:variation==4?3:2)},
                {"vowelStart",(float)start},{"vowelEnd",(float)end},{"travel",.08f+v*.82f},
                {"motionRate",.045f+v*(bank==2?.72f:.38f)},{"motionDepth",.04f+v*.68f},
                {"breath",bank==1?.58f+v*.37f:.06f+v*.35f},{"throat",.14f+v*.78f},
                {"formantShift",-5.5f+v*11.0f},{"brightness",.18f+v*.78f},
                {"attack",variation==3?.035f:.08f+v*(variation==5?2.8f:.72f)},
                {"release",.55f+v*(variation==5?5.5f:2.7f)},
                {"vibratoRate",3.5f+v*2.8f},{"vibratoDepth",.025f+v*.31f},
                {"drift",.03f+v*(variation==4?.62f:.32f)},{"consonant",.02f+v*.30f},
                {"shimmer",variation==4?.30f+v*.58f:v*.22f},{"room",.08f+v*.58f},
                {"width",.44f+v*.54f},{"output",calibratedOutput[(size_t) program]},
                {"pitchRange",(float)(bank==2?1:0)}
            }});
        }
        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
    }

    void GhostChoirProcessor::prepareToPlay (double newSampleRate, int)
    {
        sampleRate = juce::jmax (8000.0, newSampleRate);
        voices = {};
        for (auto& voice : voices) voice.note = -1;
        for (auto& line : roomDelay) line.assign ((size_t) std::ceil (sampleRate * .23), 0.0f);
        pitchBend.fill (0.0f);
        channelPressure.fill (0.0f);
        channelTimbre.fill (0.0f);
        sustainDown = smoothersReady = false;
        expression = 1.0f;
        modWheel = 0.0f;
        ageCounter = 0;
        roomWrite = scopeDivider = 0;
        roomDamp = dcInput = dcOutput = {};
        pullParameters();
        for (size_t index = 0; index < smoothers.size(); ++index)
        {
            smoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            smoothers[index].setCurrentAndTargetValue (values[index]);
        }
        smoothersReady = true;
        for (auto& value : uiScope) value.store (0.0f);
        for (auto& value : uiFormants) value.store (0.0f);
        uiScopeWrite.store (0);
        publishRestingFormants();
    }

    void GhostChoirProcessor::pullParameters()
    {
        for (size_t index = 0; index < values.size(); ++index)
        {
            values[index] = parameterPointers[index]->load();
            if (smoothersReady && smoothed[index]) smoothers[index].setTargetValue (values[index]);
        }
        uiSource.store ((int) values[(size_t) source]);
        uiSection.store ((int) values[(size_t) section]);
    }

    GhostChoirProcessor::Voice& GhostChoirProcessor::allocateVoice()
    {
        for (auto& voice : voices) if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    float GhostChoirProcessor::polyBlep (float phase, float increment) noexcept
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

    float GhostChoirProcessor::noiseSample (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state & 0xffffu) / 32767.5f - 1.0f;
    }

    void GhostChoirProcessor::handleMidi (const juce::MidiMessage& message)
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
            voice.frequency = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note);
            voice.keyDown = true;
            voice.age = ++ageCounter;
            voice.noise = 0x51ed270bu ^ (std::uint32_t) voice.note * 0x85ebca6bu;
            for (size_t singer = 0; singer < voice.phase.size(); ++singer)
                voice.phase[singer] = std::fmod ((double) voice.note * .271 + (double) singer * 1.613,
                                                (double) twoPi);
            voice.vowelPhase = (double) (voice.note % 7) * .73;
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
                roomDamp = dcInput = dcOutput = {};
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

    float GhostChoirProcessor::renderVoice (Voice& voice,
                                             const std::array<float, parameterCount>& p,
                                             std::array<float, 5>& energies) noexcept
    {
        static constexpr std::array<float, 4> bendRanges {{ 2, 12, 24, 48 }};
        static constexpr std::array<int, 4> singerCounts {{ 1, 2, 4, 8 }};
        const int channel = juce::jlimit (0, 15, voice.channel - 1);
        const int selectedSource = juce::jlimit (0, 2, (int) values[(size_t) source]);
        const int singerCount = singerCounts[(size_t) juce::jlimit (0, 3, (int) values[(size_t) section])];
        const float bend = pitchBend[(size_t) channel]
            * bendRanges[(size_t) juce::jlimit (0, 3, (int) values[(size_t) pitchRange])];
        voice.vibratoPhase += twoPi * p[(size_t) vibratoRate] / sampleRate;
        if (voice.vibratoPhase >= twoPi) voice.vibratoPhase -= twoPi;
        voice.vowelPhase += twoPi * p[(size_t) motionRate] / sampleRate;
        if (voice.vowelPhase >= twoPi) voice.vowelPhase -= twoPi;
        const float vibrato = (float) std::sin (voice.vibratoPhase) * p[(size_t) vibratoDepth]
                            * (.24f + modWheel * .76f) * .58f;
        const float targetFrequency = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
                                    * std::pow (2.0f, (bend + vibrato) / 12.0f);
        voice.frequency += (targetFrequency - voice.frequency) * .018f;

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

        const float noise = noiseSample (voice.noise);
        const float breathTarget = juce::jlimit (0.0f, 1.0f,
            p[(size_t) breath] + voice.pressure * .28f + voice.timbre * .18f);
        voice.breathState += (breathTarget - voice.breathState) * .002f;
        float voiced = 0.0f;
        const float singerNormalise = 1.0f / std::sqrt ((float) singerCount);
        for (int singer = 0; singer < singerCount; ++singer)
        {
            const float detune = ((float) singer - (float) (singerCount - 1) * .5f)
                               * (.0012f + p[(size_t) drift] * .0048f);
            const float driftLfo = (float) std::sin (voice.vowelPhase * (.31 + singer * .07)
                                                   + (double) singer * 1.91) * p[(size_t) drift] * .0018f;
            const float frequency = voice.frequency * (1.0f + detune + driftLfo);
            float increment = juce::jlimit (.000001f, .49f, frequency / (float) sampleRate);
            float phase = (float) (voice.phase[(size_t) singer] / twoPi);
            const float saw = 2.0f * phase - 1.0f - polyBlep (phase, increment);
            float pulse = phase < (.22f + p[(size_t) throat] * .34f) ? 1.0f : -1.0f;
            pulse += polyBlep (phase, increment);
            float secondEdge = phase - (.22f + p[(size_t) throat] * .34f);
            if (secondEdge < 0.0f) secondEdge += 1.0f;
            pulse -= polyBlep (secondEdge, increment);
            const float glottal = std::tanh ((pulse * .62f + saw * .38f)
                                           * (1.0f + p[(size_t) throat] * 2.1f));
            voiced += glottal * singerNormalise;
            voice.phase[(size_t) singer] += twoPi * frequency / sampleRate;
            if (voice.phase[(size_t) singer] >= twoPi) voice.phase[(size_t) singer] -= twoPi;
        }
        const float onset = juce::jlimit (0.0f, 1.0f, (.16f - voice.envelope) * 6.25f);
        const float whisper = noise * (.28f + voice.breathState * .72f);
        float sourceSample = selectedSource == 0 ? voiced * (1.0f - voice.breathState * .42f) + whisper * voice.breathState * .20f
                           : selectedSource == 1 ? whisper
                           : voiced * .58f + whisper * (.30f + voice.breathState * .42f);
        sourceSample += noise * p[(size_t) consonant] * onset * .72f;
        sourceSample += (float) std::sin (voice.phase[0] * 2.0) * p[(size_t) shimmer] * .18f;

        const int startVowel = juce::jlimit (0, 4, (int) values[(size_t) vowelStart]);
        const int endVowel = juce::jlimit (0, 4, (int) values[(size_t) vowelEnd]);
        const float motion = (float) std::sin (voice.vowelPhase) * .5f + .5f;
        const float vowelPosition = juce::jlimit (0.0f, 1.0f,
            p[(size_t) travel] + (motion - .5f) * p[(size_t) motionDepth] + voice.timbre * .24f);
        const float shift = std::pow (2.0f, p[(size_t) formantShift] / 12.0f);
        // For the display only: this voice's share of the output, so each
        // formant's level is shown as it leaves the voice.
        const float shownVoiceLevel = voice.envelope * (.60f + voice.velocity * .40f) * .34f;
        float result = 0.0f;
        for (size_t band = 0; band < 5; ++band)
        {
            float frequency = juce::jmap (vowelPosition,
                vowelFrequencies[(size_t) startVowel][band], vowelFrequencies[(size_t) endVowel][band]);
            frequency *= shift * (band == 0 ? .82f + p[(size_t) throat] * .34f : 1.0f);
            frequency = juce::jlimit (90.0f, (float) sampleRate * .44f, frequency);
            const float q = 7.5f + p[(size_t) throat] * 8.0f + (float) band * 1.15f;
            shownFormantHz[band] = frequency;
            shownFormantQ[band] = q;
            const float g = std::tan (pi * frequency / (float) sampleRate);
            const float k = 1.0f / q;
            const float a1 = 1.0f / (1.0f + g * (g + k));
            const float v3 = sourceSample - voice.formantIc2[band];
            const float v1 = a1 * voice.formantIc1[band] + a1 * g * v3;
            const float v2 = voice.formantIc2[band] + g * v1;
            voice.formantIc1[band] = 2.0f * v1 - voice.formantIc1[band];
            voice.formantIc2[band] = 2.0f * v2 - voice.formantIc2[band];
            const float gain = juce::jmap (vowelPosition,
                vowelGains[(size_t) startVowel][band], vowelGains[(size_t) endVowel][band]);
            const float brightnessGain = std::pow (.38f + p[(size_t) brightness] * .92f, (float) band * .55f);
            result += v1 * gain * brightnessGain * (2.2f + (float) band * .34f);
            voice.formantEnergy[band] += (std::abs (v1) - voice.formantEnergy[band]) * .004f;
            energies[band] = juce::jmax (energies[band], voice.formantEnergy[band] * gain * brightnessGain
                                                             * (2.2f + (float) band * .34f) * shownVoiceLevel);
        }
        uiVowel.store (vowelPosition);
        return result * voice.envelope * (.60f + voice.velocity * .40f) * .34f;
    }

    float GhostChoirProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0.0f;
        const float magnitude = std::abs (value);
        if (magnitude <= .985f) return value;
        return std::copysign (.985f + .015f * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), value);
    }

    // For the display only. With no voice sounding nothing works the formants
    // out, so this puts them where the settings would: the same sums as
    // renderVoice, with the vowel motion at its centre and no MPE timbre.
    void GhostChoirProcessor::publishRestingFormants() noexcept
    {
        const auto current = [this] (ParameterIndex index)
        {
            const auto slot = (size_t) index;
            return smoothersReady && smoothed[slot] ? smoothers[slot].getCurrentValue() : values[slot];
        };
        const int startVowel = juce::jlimit (0, 4, (int) values[(size_t) vowelStart]);
        const int endVowel = juce::jlimit (0, 4, (int) values[(size_t) vowelEnd]);
        const float position = juce::jlimit (0.0f, 1.0f, current (travel));
        const float shift = std::pow (2.0f, current (formantShift) / 12.0f);
        const float throatNow = current (throat);
        for (size_t band = 0; band < 5; ++band)
        {
            float frequency = juce::jmap (position,
                vowelFrequencies[(size_t) startVowel][band], vowelFrequencies[(size_t) endVowel][band]);
            frequency *= shift * (band == 0 ? .82f + throatNow * .34f : 1.0f);
            frequency = juce::jlimit (90.0f, (float) sampleRate * .44f, frequency);
            uiFormantHz[band].store (frequency, std::memory_order_relaxed);
            uiFormantQ[band].store (7.5f + throatNow * 8.0f + (float) band * 1.15f, std::memory_order_relaxed);
        }
        uiVowel.store (position, std::memory_order_relaxed);
    }

    void GhostChoirProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels() > 1;
        float blockPeak = 0.0f, blockEnergy = 0.0f;
        bool voiceSounded = false;
        std::array<float, 5> formantPeaks {};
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
                const float value = renderVoice (voice, p, formantPeaks);
                if (voice.note < 0) continue;
                ++active;
                const float pan = juce::jlimit (-1.0f, 1.0f, ((float) note - 60.0f) / 40.0f)
                                * p[(size_t) width] * .52f;
                const float angle = (pan + 1.0f) * pi * .25f;
                left += value * std::cos (angle);
                right += value * std::sin (angle);
            }
            voiceSounded = voiceSounded || active > 0;
            const float normalise = expression / std::sqrt ((float) juce::jmax (1, active));
            left *= normalise;
            right *= normalise;

            const int roomSize = (int) roomDelay[0].size();
            const int tapLeft = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .103));
            const int tapRight = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .173));
            const float tailLeft = roomDelay[0][(size_t) ((roomWrite - tapLeft + roomSize) % roomSize)];
            const float tailRight = roomDelay[1][(size_t) ((roomWrite - tapRight + roomSize) % roomSize)];
            roomDamp[0] += (tailLeft - roomDamp[0]) * .075f;
            roomDamp[1] += (tailRight - roomDamp[1]) * .075f;
            const float feedback = .36f + p[(size_t) room] * .42f;
            roomDelay[0][(size_t) roomWrite] = std::tanh (left + roomDamp[1] * feedback);
            roomDelay[1][(size_t) roomWrite] = std::tanh (right + roomDamp[0] * feedback);
            if (++roomWrite >= roomSize) roomWrite = 0;
            left += (tailLeft * .40f + roomDamp[1] * .12f) * p[(size_t) room];
            right += (tailRight * .40f + roomDamp[0] * .12f) * p[(size_t) room];

            const float mid = (left + right) * .5f;
            const float side = (left - right) * .5f * p[(size_t) width];
            const float gain = juce::Decibels::decibelsToGain (p[(size_t) output]);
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
            blockEnergy = juce::jmax (blockEnergy, std::abs (left) + std::abs (right));
            if (++scopeDivider >= 8)
            {
                scopeDivider = 0;
                const int write = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((write + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
                uiScope[(size_t) write].store (left);
            }
        }
        for (size_t band = 0; band < formantPeaks.size(); ++band)
            uiFormants[band].store (juce::jmax (formantPeaks[band], uiFormants[band].load() * .88f));
        if (voiceSounded)
        {
            for (size_t band = 0; band < shownFormantHz.size(); ++band)
            {
                uiFormantHz[band].store (shownFormantHz[band], std::memory_order_relaxed);
                uiFormantQ[band].store (shownFormantQ[band], std::memory_order_relaxed);
            }
        }
        else
            publishRestingFormants();
        uiVoiceEnergy.store (juce::jmax (blockEnergy, uiVoiceEnergy.load() * .86f));
        uiOutput.store (juce::jmax (blockPeak, uiOutput.load() * .84f));
    }

    void GhostChoirProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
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
        for (const auto& voice : voices) if (voice.note >= 0) ++active;
        uiActiveVoices.store (active);
    }

    juce::AudioProcessorEditor* GhostChoirProcessor::createEditor()
    {
        return new GhostChoirEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::GhostChoirProcessor();
}
#endif
