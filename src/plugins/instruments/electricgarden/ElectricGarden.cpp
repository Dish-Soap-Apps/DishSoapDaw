#include "ElectricGarden.h"
#include "ElectricGardenEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float pi = juce::MathConstants<float>::pi;
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        constexpr std::array<const char*, ElectricGardenProcessor::parameterCount> parameterIds {{
            "model", "hardness", "pickupPosition", "pickupDistance", "bark", "bell", "damper",
            "decay", "release", "keyNoise", "releaseNoise", "sympathy", "velocityCurve",
            "tone", "drive", "amp", "tremoloRate", "tremoloDepth", "stereoPhase", "chorus",
            "room", "width", "output"
        }};
    }

    juce::AudioProcessorValueTreeState::ParameterLayout ElectricGardenProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "model", 1 }, "Mechanism",
                    StringArray { "Tine", "Reed", "Clav" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "hardness", 1 }, "Hammer Hardness",
                    NormalisableRange<float> (0, 1, .001f), .48f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "pickupPosition", 1 }, "Pickup Position",
                    NormalisableRange<float> (.05f, .95f, .001f), .31f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "pickupDistance", 1 }, "Pickup Distance",
                    NormalisableRange<float> (.05f, 1, .001f), .36f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bark", 1 }, "Bark",
                    NormalisableRange<float> (0, 1, .001f), .28f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bell", 1 }, "Bell",
                    NormalisableRange<float> (0, 1, .001f), .34f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "damper", 1 }, "Damper",
                    NormalisableRange<float> (0, 1, .001f), .34f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Natural Decay",
                    NormalisableRange<float> (.25f, 14, .001f, .35f), 4.8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release",
                    NormalisableRange<float> (.02f, 4, .001f, .35f), .42f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "keyNoise", 1 }, "Key Noise",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "releaseNoise", 1 }, "Release Noise",
                    NormalisableRange<float> (0, 1, .001f), .1f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sympathy", 1 }, "Sympathetic Resonance",
                    NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "velocityCurve", 1 }, "Velocity Curve",
                    NormalisableRange<float> (-1, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone",
                    NormalisableRange<float> (700, 20000, 1, .38f), 14500));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Amplifier Drive",
                    NormalisableRange<float> (0, 1, .001f), .2f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "amp", 1 }, "Amplifier",
                    StringArray { "Direct", "Suitcase", "Combo" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tremoloRate", 1 }, "Tremolo Rate",
                    NormalisableRange<float> (.1f, 12, .001f, .45f), 4.7f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tremoloDepth", 1 }, "Tremolo Depth",
                    NormalisableRange<float> (0, 1, .001f), .34f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "stereoPhase", 1 }, "Tremolo Stereo Phase",
                    NormalisableRange<float> (0, 180, .1f), 145));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "chorus", 1 }, "Chorus",
                    NormalisableRange<float> (0, 1, .001f), .16f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room",
                    NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                    NormalisableRange<float> (0, 1, .001f), .72f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                    NormalisableRange<float> (-24, 6, .1f), -6));
        return result;
    }

    ElectricGardenProcessor::ElectricGardenProcessor()
        : PluginBase ("Electric Garden", layout(), Kind::synth)
    {
        tailSeconds = 8.0f;
        for (size_t index = 0; index < parameterPointers.size(); ++index)
            parameterPointers[index] = apvts.getRawParameterValue (parameterIds[index]);
        smoothed.fill (true);
        smoothed[(size_t) model] = false;
        smoothed[(size_t) amp] = false;

        auto preset = [this] (const char* name, int mechanism, float hard, float pickup, float distance,
                              float barkAmount, float bellAmount, float damp, float decayTime, float releaseTime,
                              float key, float releaseKey, float sympathetic, float curve, float toneHz,
                              float driveAmount, int amplifier, float tremRate, float tremDepth, float phase,
                              float chorusAmount, float roomAmount, float widthAmount, float outputDb)
        {
            factoryPresets.push_back ({ name, {
                { "model", (float) mechanism }, { "hardness", hard }, { "pickupPosition", pickup },
                { "pickupDistance", distance }, { "bark", barkAmount }, { "bell", bellAmount },
                { "damper", damp }, { "decay", decayTime }, { "release", releaseTime },
                { "keyNoise", key }, { "releaseNoise", releaseKey }, { "sympathy", sympathetic },
                { "velocityCurve", curve }, { "tone", toneHz }, { "drive", driveAmount },
                { "amp", (float) amplifier }, { "tremoloRate", tremRate }, { "tremoloDepth", tremDepth },
                { "stereoPhase", phase }, { "chorus", chorusAmount }, { "room", roomAmount },
                { "width", widthAmount }, { "output", outputDb }
            }});
        };

        preset ("Init Garden", 0,.48f,.31f,.36f,.28f,.34f,.34f,4.8f,.42f,.12f,.10f,.18f,.12f,14500,.20f,1,4.7f,.34f,145,.16f,.12f,.72f,-13);
        preset ("Silver Suitcase",0,.44f,.28f,.32f,.24f,.38f,.30f,5.6f,.46f,.10f,.08f,.20f,.18f,15100,.22f,1,4.6f,.42f,165,.12f,.10f,.86f,-13);
        preset ("Warm Seventy Three",0,.31f,.36f,.48f,.18f,.20f,.42f,6.8f,.65f,.18f,.12f,.28f,-.08f,8900,.28f,1,3.9f,.28f,130,.22f,.18f,.70f,-12);
        preset ("Bell Tines",0,.72f,.22f,.18f,.18f,.82f,.22f,5.2f,.38f,.06f,.05f,.16f,.32f,19000,.12f,0,5.1f,.12f,90,.08f,.08f,.76f,-15);
        preset ("Dyno Glass",0,.84f,.17f,.12f,.36f,.92f,.20f,4.4f,.30f,.05f,.04f,.12f,.48f,20000,.20f,0,5.4f,.18f,150,.18f,.08f,.92f,-17);
        preset ("Barked Stage",0,.58f,.42f,.28f,.78f,.28f,.34f,3.8f,.30f,.14f,.12f,.12f,.28f,12400,.48f,2,5.8f,.20f,120,.08f,.07f,.64f,-16);
        preset ("Suitcase Tremolo",0,.46f,.30f,.34f,.30f,.34f,.33f,5.8f,.48f,.11f,.08f,.22f,.15f,14200,.24f,1,5.6f,.78f,180,.10f,.12f,1,-15);
        preset ("Stereo Petals",0,.38f,.34f,.38f,.22f,.42f,.30f,7.2f,.75f,.06f,.05f,.32f,.06f,15600,.16f,1,3.2f,.48f,180,.58f,.28f,1,-15);
        preset ("Midnight Tine",0,.26f,.48f,.62f,.20f,.12f,.48f,8.6f,1.1f,.18f,.18f,.42f,-.18f,6100,.36f,2,2.8f,.22f,110,.30f,.36f,.74f,-12);
        preset ("Broken Pickup",0,.76f,.73f,.16f,.68f,.58f,.38f,3.2f,.26f,.28f,.24f,.10f,.36f,11200,.68f,2,6.8f,.16f,75,.06f,.06f,.46f,-18);
        preset ("Soft Felt Tines",0,.12f,.40f,.74f,.06f,.08f,.62f,9.4f,1.6f,.08f,.10f,.50f,-.34f,5200,.08f,0,2.2f,.08f,90,.34f,.48f,.84f,-9);
        preset ("Celestial Garden",0,.66f,.19f,.20f,.12f,.74f,.18f,11.5f,2.2f,.04f,.04f,.72f,.16f,17600,.10f,0,1.7f,.36f,180,.72f,.68f,1,-17);

        preset ("Copper Reed",1,.42f,.35f,.38f,.38f,.18f,.42f,3.8f,.38f,.20f,.16f,.16f,.12f,11800,.34f,1,5.0f,.36f,150,.08f,.10f,.70f,-14);
        preset ("Bitey Two Hundred",1,.72f,.25f,.20f,.72f,.26f,.28f,2.9f,.25f,.18f,.14f,.10f,.38f,17200,.50f,2,5.8f,.22f,110,.06f,.06f,.62f,-17);
        preset ("Reed and Speaker",1,.48f,.42f,.44f,.56f,.12f,.38f,4.2f,.42f,.22f,.18f,.22f,.18f,9600,.54f,2,4.3f,.18f,90,.10f,.14f,.58f,-16);
        preset ("Soft Reed Room",1,.18f,.46f,.68f,.14f,.08f,.58f,6.8f,1.0f,.12f,.12f,.48f,-.22f,6800,.18f,1,3.4f,.20f,160,.28f,.54f,.82f,-10);
        preset ("Reed Tremolo",1,.44f,.34f,.34f,.42f,.16f,.40f,4.5f,.40f,.16f,.13f,.20f,.10f,12600,.32f,1,6.2f,.82f,180,.06f,.12f,1,-16);
        preset ("Dirty Parlour",1,.62f,.54f,.24f,.86f,.10f,.48f,2.6f,.22f,.32f,.28f,.08f,.26f,7200,.86f,2,4.1f,.14f,70,.04f,.18f,.42f,-19);
        preset ("Honey Reed",1,.30f,.38f,.52f,.34f,.14f,.46f,5.4f,.62f,.15f,.12f,.32f,-.04f,8200,.36f,1,3.7f,.32f,140,.20f,.24f,.72f,-12);
        preset ("Neon Reed",1,.78f,.16f,.12f,.66f,.48f,.24f,3.1f,.28f,.10f,.08f,.14f,.44f,19000,.42f,0,7.2f,.28f,180,.42f,.12f,1,-18);

        preset ("Clean Clav",2,.56f,.28f,.22f,.30f,.26f,.66f,1.8f,.16f,.24f,.22f,.06f,.28f,15800,.18f,0,5.4f,.08f,90,.05f,.04f,.44f,-13);
        preset ("Clav Wah Point",2,.68f,.62f,.14f,.54f,.38f,.58f,1.4f,.13f,.28f,.24f,.04f,.40f,18500,.30f,2,5.8f,.10f,80,.04f,.03f,.36f,-16);
        preset ("Muted Clav",2,.34f,.44f,.58f,.18f,.08f,.92f,.72f,.08f,.20f,.26f,.02f,-.08f,6200,.28f,2,4.8f,.06f,60,.02f,.03f,.28f,-8);
        preset ("Funk Wire",2,.82f,.22f,.10f,.74f,.52f,.48f,1.25f,.10f,.32f,.28f,.04f,.52f,20000,.58f,2,6.4f,.12f,120,.08f,.04f,.50f,-19);
        preset ("Chorus Clav",2,.52f,.32f,.28f,.32f,.22f,.60f,2.0f,.18f,.18f,.18f,.08f,.18f,14600,.20f,0,4.4f,.10f,180,.72f,.14f,1,-15);
        preset ("Plucked Moss",2,.22f,.48f,.72f,.12f,.06f,.82f,2.8f,.36f,.10f,.14f,.24f,-.30f,4800,.12f,0,2.1f,.04f,90,.38f,.42f,.78f,-9);
        preset ("Wire Harp",2,.46f,.18f,.18f,.18f,.56f,.38f,4.2f,.72f,.06f,.08f,.58f,.10f,16800,.08f,0,1.8f,.18f,180,.62f,.56f,1,-16);
        preset ("Hot Clav Cabinet",2,.74f,.56f,.16f,.88f,.30f,.54f,1.1f,.09f,.38f,.34f,.03f,.46f,12800,.92f,2,7.4f,.18f,100,.04f,.08f,.38f,-21);

        preset ("Garden Ballad",0,.24f,.38f,.56f,.14f,.18f,.46f,9.8f,1.4f,.08f,.08f,.58f,-.20f,7800,.16f,1,3.1f,.28f,160,.42f,.52f,.92f,-11);
        preset ("Reed Cathedral",1,.38f,.30f,.46f,.28f,.22f,.34f,8.2f,1.8f,.10f,.08f,.74f,-.04f,10400,.20f,1,2.4f,.44f,180,.56f,.76f,1,-15);
        preset ("Prepared Greenhouse",2,.88f,.77f,.08f,.82f,.74f,.72f,2.2f,.22f,.46f,.42f,.30f,.58f,17800,.72f,2,8.8f,.26f,45,.22f,.24f,.88f,-22);
        preset ("Electric Dawn",0,.52f,.26f,.30f,.34f,.54f,.26f,12.0f,2.8f,.04f,.04f,.82f,.22f,18400,.22f,1,1.3f,.52f,180,.78f,.82f,1,-18);

        // Calibrated against the deterministic four-chord audition phrase so
        // changing mechanisms or cabinets does not create a volume jump.
        constexpr std::array<float, 32> calibratedOutput {{
            -6.2f, -6.1f, -7.4f, -4.5f, -4.4f, -10.7f, -5.2f, -4.7f,
            -10.4f, -10.4f, -3.3f, -1.4f, -6.0f, -7.9f, -10.3f, -5.2f,
            -4.5f, -10.0f, -6.7f, -1.5f, 3.7f, -2.0f, 0.9f, 0.7f,
            4.1f, 2.9f, 6.0f, -2.7f, -5.6f, -4.2f, -3.6f, -5.5f
        }};
        for (size_t presetIndex = 0; presetIndex < factoryPresets.size(); ++presetIndex)
            for (auto& value : factoryPresets[presetIndex].values)
                if (value.first == "output") value.second = calibratedOutput[presetIndex];

        jassert (factoryPresets.size() == 32);
        jassert (validateFactoryPrograms().wasOk());
    }

    void ElectricGardenProcessor::prepareToPlay (double newSampleRate, int)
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
        tremoloPhase = chorusPhase = 0.0;
        chorusWrite = roomWrite = scopeDivider = 0;
        toneState = cabinetLow = cabinetHigh = dcInput = dcOutput = roomState = {};
        for (auto& channel : chorusDelay)
            channel.assign ((size_t) std::ceil (sampleRate * .05), 0.0f);
        for (auto& channel : roomDelay)
            channel.assign ((size_t) std::ceil (sampleRate * .13), 0.0f);
        smoothersReady = false;
        pullParameters();
        for (size_t index = 0; index < smoothers.size(); ++index)
        {
            smoothers[index].reset (sampleRate, index == (size_t) output ? .04 : .025);
            smoothers[index].setCurrentAndTargetValue (values[index]);
        }
        smoothersReady = true;
        for (auto& key : uiKeyEnergy) key.store (0.0f);
        for (auto& sample : uiScope) sample.store (0.0f);
        for (auto& sample : uiPickupScope) sample.store (0.0f);
        for (auto& note : uiVoiceNote) note.store (0);
        for (auto& energy : uiVoiceEnergy) energy.store (0.0f);
        uiScopeWrite.store (0);
    }

    void ElectricGardenProcessor::pullParameters()
    {
        for (size_t index = 0; index < values.size(); ++index)
        {
            values[index] = parameterPointers[index]->load();
            if (smoothersReady && smoothed[index])
                smoothers[index].setTargetValue (values[index]);
        }
        uiModel.store ((int) values[(size_t) model]);
    }

    ElectricGardenProcessor::Voice& ElectricGardenProcessor::allocateVoice()
    {
        for (auto& voice : voices)
            if (voice.note < 0) return voice;
        return *std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
        {
            return a.age < b.age;
        });
    }

    float ElectricGardenProcessor::noiseSample (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state & 0xffffu) / 32767.5f - 1.0f;
    }

    void ElectricGardenProcessor::handleMidi (const juce::MidiMessage& message)
    {
        const int channel = juce::jlimit (0, 15, message.getChannel() - 1);
        if (message.isNoteOn())
        {
            auto& voice = allocateVoice();
            voice = {};
            voice.note = message.getNoteNumber();
            voice.channel = message.getChannel();
            voice.model = juce::jlimit (0, 2, (int) values[(size_t) model]);
            voice.velocity = message.getFloatVelocity();
            voice.pressure = channelPressure[(size_t) channel];
            voice.timbre = channelTimbre[(size_t) channel];
            voice.keyDown = true;
            voice.age = ++ageCounter;
            voice.noise = 0x9e3779b9u ^ (std::uint32_t) voice.note * 0x85ebca6bu
                                            ^ (std::uint32_t) voice.age;
            const float curve = values[(size_t) velocityCurve];
            const float shapedVelocity = std::pow (juce::jmax (.001f, voice.velocity),
                                                   std::pow (2.0f, -curve * 1.45f));
            const float hard = values[(size_t) hardness];
            for (size_t partial = 0; partial < voice.envelope.size(); ++partial)
            {
                const float brightness = (float) partial / 5.0f;
                const float modelTilt = voice.model == 0 ? .74f : voice.model == 1 ? .58f : .86f;
                voice.envelope[partial] = shapedVelocity
                    * std::exp (-brightness * (2.2f - hard * 1.55f) * modelTilt)
                    * (partial == 0 ? 1.0f : .72f + hard * .44f);
                voice.phase[partial] = std::fmod ((double) voice.note * (double) (partial + 2) * .137,
                                                  (double) twoPi);
            }
            voice.strikeEnvelope = .35f + shapedVelocity * .65f;
        }
        else if (message.isNoteOff())
        {
            for (auto& voice : voices)
                if (voice.note == message.getNoteNumber() && voice.channel == message.getChannel() && voice.keyDown)
                {
                    voice.keyDown = false;
                    voice.sustained = sustainDown;
                    voice.releasing = ! sustainDown;
                    if (voice.releasing) voice.releaseEnvelope = .35f + voice.velocity * .65f;
                }
        }
        else if (message.isSustainPedalOn())
            sustainDown = true;
        else if (message.isSustainPedalOff())
        {
            sustainDown = false;
            for (auto& voice : voices)
                if (voice.sustained)
                {
                    voice.sustained = false;
                    voice.releasing = true;
                    voice.releaseEnvelope = .35f + voice.velocity * .65f;
                }
        }
        else if (message.isPitchWheel())
            pitchBend[(size_t) channel] = (float) (message.getPitchWheelValue() - 8192) / 8192.0f * 2.0f;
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
                for (auto& line : roomDelay) std::fill (line.begin(), line.end(), 0.0f);
                toneState = cabinetLow = cabinetHigh = dcInput = dcOutput = roomState = {};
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
                voice.releaseEnvelope = .5f;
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

    float ElectricGardenProcessor::renderVoice (Voice& voice,
                                                 const std::array<float, parameterCount>& p) noexcept
    {
        static constexpr std::array<std::array<float, 6>, 3> ratios {{
            {{ 1.0f, 2.006f, 3.96f, 5.43f, 7.88f, 10.91f }},
            {{ 1.0f, 1.998f, 3.012f, 4.018f, 5.045f, 6.08f }},
            {{ 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f }}
        }};
        static constexpr std::array<std::array<float, 6>, 3> modelLevels {{
            {{ 1.0f, .46f, .29f, .19f, .12f, .075f }},
            {{ 1.0f, .52f, .34f, .23f, .16f, .11f }},
            {{ 1.0f, .66f, .46f, .32f, .23f, .17f }}
        }};

        const int mechanism = juce::jlimit (0, 2, voice.model);
        const int channel = juce::jlimit (0, 15, voice.channel - 1);
        const float baseFrequency = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note)
                                  * std::pow (2.0f, pitchBend[(size_t) channel] / 12.0f);
        const float hard = juce::jlimit (0.0f, 1.0f, p[(size_t) hardness] + voice.timbre * .18f);
        const float pickup = p[(size_t) pickupPosition];
        const float distance = p[(size_t) pickupDistance];
        const float damp = p[(size_t) damper];
        const float naturalScale = mechanism == 0 ? 1.0f : mechanism == 1 ? .68f : .28f;
        float outputSample = 0.0f;
        float remaining = 0.0f;

        for (size_t partial = 0; partial < voice.envelope.size(); ++partial)
        {
            const float harmonic = ratios[(size_t) mechanism][partial];
            const float frequency = baseFrequency * harmonic;
            const float nyquistFade = juce::jlimit (0.0f, 1.0f,
                ((float) sampleRate * .48f - frequency) / ((float) sampleRate * .10f));
            voice.phase[partial] += (double) twoPi * frequency / sampleRate;
            if (voice.phase[partial] >= twoPi) voice.phase[partial] -= twoPi;

            float decaySeconds = p[(size_t) decay] * naturalScale
                / (1.0f + (float) partial * (.12f + damp * .58f));
            if (voice.releasing)
                decaySeconds = p[(size_t) release] / (1.0f + (float) partial * .24f);
            // Decay/release controls describe an approximately -60 dB time,
            // rather than one exponential time constant (which would leave
            // inaudible voices alive for many displayed release durations).
            voice.envelope[partial] *= std::exp (-6.907755f / (juce::jmax (.003f, decaySeconds)
                                                               * (float) sampleRate));
            remaining += voice.envelope[partial];

            const float pickupResponse = std::sin (pi * harmonic * pickup);
            const float distanceLoss = std::exp (-distance * (float) partial * .32f);
            const float bellLift = 1.0f + p[(size_t) bell] * (float) partial * .22f;
            float oscillator = std::sin ((float) voice.phase[partial]);
            if (mechanism == 1)
                oscillator = std::tanh (oscillator * (1.15f + hard * .9f));
            outputSample += oscillator * voice.envelope[partial]
                * modelLevels[(size_t) mechanism][partial] * pickupResponse * distanceLoss
                * bellLift * nyquistFade;
        }

        const float strikeTime = .0015f + (1.0f - hard) * .012f;
        voice.strikeEnvelope *= std::exp (-1.0f / (strikeTime * (float) sampleRate));
        voice.releaseEnvelope *= std::exp (-1.0f / (.018f * (float) sampleRate));
        const float mechanics = noiseSample (voice.noise)
            * (voice.strikeEnvelope * p[(size_t) keyNoise] * (.25f + hard * .75f)
               + voice.releaseEnvelope * p[(size_t) releaseNoise]) * .22f;
        outputSample += mechanics;

        const float barkDrive = p[(size_t) bark] * (1.0f + voice.velocity * 1.4f + voice.pressure * .8f);
        outputSample = std::tanh (outputSample * (1.0f + barkDrive * 2.6f))
                     / (1.0f + barkDrive * .7f);
        outputSample *= .20f + voice.velocity * .30f;

        if (remaining < .00004f && voice.strikeEnvelope < .00004f && voice.releaseEnvelope < .00004f)
        {
            voice = {};
            voice.note = -1;
        }
        return outputSample;
    }

    float ElectricGardenProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0.0f;
        const float magnitude = std::abs (value);
        if (magnitude <= .985f) return value;
        return std::copysign (.985f + .015f * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), value);
    }

    void ElectricGardenProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const bool stereo = buffer.getNumChannels() > 1;
        float blockPeak = 0.0f, pickupMeter = 0.0f;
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
                const float pan = (((float) note - 60.0f) / 36.0f)
                                * p[(size_t) width] * .72f;
                const float angle = (juce::jlimit (-1.0f, 1.0f, pan) + 1.0f) * pi * .25f;
                left += voiceSample * std::cos (angle);
                right += voiceSample * std::sin (angle);
            }
            const float normalise = 1.0f / std::sqrt ((float) juce::jmax (1, active));
            left *= normalise * expression;
            right *= normalise * expression;
            pickupMeter = juce::jmax (pickupMeter, juce::jmax (std::abs (left), std::abs (right)));
            const float pickupMid = (left + right) * .5f;      // display only

            const int chorusSize = (int) chorusDelay[0].size();
            const float chorusAmount = p[(size_t) chorus];
            const float chorusLfo = (float) std::sin (chorusPhase);
            const float chorusLfoR = (float) std::sin (chorusPhase + pi * .67f);
            auto delayed = [&] (int channel, float delaySamples)
            {
                float read = (float) chorusWrite - delaySamples;
                while (read < 0.0f) read += (float) chorusSize;
                const int a = (int) read;
                const int b = (a + 1) % chorusSize;
                const float fraction = read - (float) a;
                return chorusDelay[(size_t) channel][(size_t) a]
                    + (chorusDelay[(size_t) channel][(size_t) b]
                       - chorusDelay[(size_t) channel][(size_t) a]) * fraction;
            };
            const float delayedL = delayed (0, (8.5f + chorusLfo * 2.2f) * (float) sampleRate * .001f);
            const float delayedR = delayed (1, (10.3f + chorusLfoR * 2.7f) * (float) sampleRate * .001f);
            chorusDelay[0][(size_t) chorusWrite] = left;
            chorusDelay[1][(size_t) chorusWrite] = right;
            if (++chorusWrite >= chorusSize) chorusWrite = 0;
            left = left * (1.0f - chorusAmount * .34f) + delayedL * chorusAmount * .52f;
            right = right * (1.0f - chorusAmount * .34f) + delayedR * chorusAmount * .52f;
            chorusPhase += twoPi * .31 / sampleRate;
            if (chorusPhase >= twoPi) chorusPhase -= twoPi;

            const float tremDepth = juce::jlimit (0.0f, 1.0f,
                p[(size_t) tremoloDepth] + modWheel * (1.0f - p[(size_t) tremoloDepth]) * .8f);
            const float phaseOffset = p[(size_t) stereoPhase] * pi / 180.0f;
            const float tremL = 1.0f - tremDepth * (.5f + .5f * (float) std::sin (tremoloPhase));
            const float tremR = 1.0f - tremDepth * (.5f + .5f * (float) std::sin (tremoloPhase + phaseOffset));
            left *= tremL;
            right *= tremR;
            tremoloPhase += twoPi * p[(size_t) tremoloRate] / sampleRate;
            if (tremoloPhase >= twoPi) tremoloPhase -= twoPi;

            const int amplifier = juce::jlimit (0, 2, (int) values[(size_t) amp]);
            const float driveAmount = p[(size_t) drive];
            std::array<float*, 2> channels {{ &left, &right }};
            for (size_t channel = 0; channel < channels.size(); ++channel)
            {
                float& value = *channels[channel];
                const float lowCoefficient = amplifier == 2 ? .006f : .012f;
                cabinetLow[channel] += lowCoefficient * (value - cabinetLow[channel]);
                const float highInput = value - cabinetLow[channel] * (amplifier == 2 ? .42f : .12f);
                cabinetHigh[channel] += .18f * (highInput - cabinetHigh[channel]);
                if (amplifier == 1)
                    value = std::tanh ((value + cabinetLow[channel] * .14f)
                                      * (1.0f + driveAmount * 4.2f)) / (1.0f + driveAmount * 1.15f);
                else if (amplifier == 2)
                    value = std::tanh ((cabinetHigh[channel] * 1.18f + cabinetLow[channel] * .20f)
                                      * (1.0f + driveAmount * 6.0f)) / (1.0f + driveAmount * 1.45f);
                else
                    value = std::tanh (value * (1.0f + driveAmount * 2.0f)) / (1.0f + driveAmount * .55f);

                const float toneCoefficient = 1.0f - std::exp (-twoPi * p[(size_t) tone] / (float) sampleRate);
                toneState[channel] += toneCoefficient * (value - toneState[channel]);
                value = toneState[channel];
            }

            const int roomSize = (int) roomDelay[0].size();
            const int delayL = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .061));
            const int delayR = juce::jlimit (1, roomSize - 1, (int) (sampleRate * .089));
            const int readL = (roomWrite - delayL + roomSize) % roomSize;
            const int readR = (roomWrite - delayR + roomSize) % roomSize;
            const float tailL = roomDelay[0][(size_t) readL];
            const float tailR = roomDelay[1][(size_t) readR];
            const float feedback = .28f + p[(size_t) room] * .36f;
            const float sympathyAmount = p[(size_t) sympathy];
            roomState[0] += .08f * (tailL - roomState[0]);
            roomState[1] += .08f * (tailR - roomState[1]);
            roomDelay[0][(size_t) roomWrite] = std::tanh (left + tailR * feedback);
            roomDelay[1][(size_t) roomWrite] = std::tanh (right + tailL * feedback);
            if (++roomWrite >= roomSize) roomWrite = 0;
            left += tailL * p[(size_t) room] * .42f + roomState[1] * sympathyAmount * .10f;
            right += tailR * p[(size_t) room] * .42f + roomState[0] * sympathyAmount * .10f;

            const float mid = (left + right) * .5f;
            const float side = (left - right) * .5f * p[(size_t) width];
            left = mid + side;
            right = mid - side;
            const float gain = juce::Decibels::decibelsToGain (p[(size_t) output]);
            left *= gain;
            right *= gain;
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
                uiScope[(size_t) write].store ((left + right) * .5f, std::memory_order_relaxed);
                uiPickupScope[(size_t) write].store (pickupMid, std::memory_order_relaxed);
            }
            uiActiveVoices.store (active);
        }
        uiPickupEnergy.store (juce::jmax (pickupMeter, uiPickupEnergy.load() * .82f));
        uiOutputLevel.store (juce::jmax (blockPeak, uiOutputLevel.load() * .84f));
        uiTremolo.store (.5f + .5f * (float) std::sin (tremoloPhase));
    }

    void ElectricGardenProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParameters();
        buffer.clear();
        int position = 0;
        for (const auto metadata : midi)
        {
            const int eventPosition = juce::jlimit (position, buffer.getNumSamples(), metadata.samplePosition);
            if (eventPosition > position)
                processRange (buffer, position, eventPosition - position);
            handleMidi (metadata.getMessage());
            position = eventPosition;
        }
        if (position < buffer.getNumSamples())
            processRange (buffer, position, buffer.getNumSamples() - position);
        midi.clear();

        std::array<float, 24> keyLevels {};
        int active = 0;
        for (const auto& voice : voices)
            if (voice.note >= 0)
            {
                ++active;
                float energy = 0.0f;
                for (float envelope : voice.envelope) energy += envelope;
                auto& level = keyLevels[(size_t) (voice.note % 24)];
                level = juce::jmax (level, juce::jlimit (0.0f, 1.0f, energy * .34f));
            }
        uiActiveVoices.store (active);
        for (size_t index = 0; index < keyLevels.size(); ++index)
            uiKeyEnergy[index].store (keyLevels[index]);
        for (size_t index = 0; index < voices.size(); ++index)
        {
            const auto& voice = voices[index];
            float energy = 0.0f;
            if (voice.note >= 0)
                for (float envelope : voice.envelope) energy += envelope;
            uiVoiceNote[index].store (voice.note >= 0 ? voice.note + 1 : 0, std::memory_order_relaxed);
            uiVoiceEnergy[index].store (juce::jlimit (0.0f, 1.0f, energy * .34f), std::memory_order_relaxed);
        }
    }

    juce::AudioProcessorEditor* ElectricGardenProcessor::createEditor()
    {
        return new ElectricGardenEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ElectricGardenProcessor();
}
#endif
