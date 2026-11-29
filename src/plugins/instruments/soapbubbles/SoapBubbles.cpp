#include "SoapBubbles.h"
#include "SoapBubblesEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
using APVTS = juce::AudioProcessorValueTreeState;

APVTS::ParameterLayout SoapBubblesProcessor::layout()
{
    using namespace juce;
    APVTS::ParameterLayout result;
    const char* layerNames[] { "Pearl", "Rose", "Sky", "Gold" };
    constexpr float defaultMorph[] { 0, 1, 2, 3 };
    constexpr float defaultLevel[] { .8f, .58f, .42f, .24f };
    constexpr int defaultOctave[] { 2, 2, 3, 1 };
    constexpr float defaultDetune[] { 0, 7, -9, 3 };
    constexpr float defaultMotion[] { .12f, -.18f, .26f, -.31f };
    for (int i = 0; i < 4; ++i)
    {
        const auto prefix = "layer" + String (i + 1);
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Morph", 1 },
                    String (layerNames[i]) + " Morph", NormalisableRange<float> (0, 3, .001f), defaultMorph[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Level", 1 },
                    String (layerNames[i]) + " Level", NormalisableRange<float> (0, 1, .001f), defaultLevel[i]));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { prefix + "Octave", 1 },
                    String (layerNames[i]) + " Register", StringArray { "-2", "-1", "0", "+1", "+2" }, defaultOctave[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Detune", 1 },
                    String (layerNames[i]) + " Detune", NormalisableRange<float> (-35, 35, .1f), defaultDetune[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Motion", 1 },
                    String (layerNames[i]) + " Motion", NormalisableRange<float> (-1, 1, .001f), defaultMotion[i]));
    }
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Attack",
                NormalisableRange<float> (.002f, 8, .001f, .34f), .65f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Decay",
                NormalisableRange<float> (.02f, 10, .001f, .35f), 1.8f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sustain", 1 }, "Sustain",
                NormalisableRange<float> (0, 1, .001f), .82f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release",
                NormalisableRange<float> (.03f, 16, .001f, .33f), 4.5f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cutoff", 1 }, "Filter",
                NormalisableRange<float> (90, 19000, 1, .34f), 4200));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Resonance",
                NormalisableRange<float> (0, .92f, .001f), .22f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "filterMotion", 1 }, "Filter Motion",
                NormalisableRange<float> (-1, 1, .001f), .35f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionRate", 1 }, "Motion Rate",
                NormalisableRange<float> (.01f, 4, .001f, .35f), .12f));
    result.add (std::make_unique<AudioParameterChoice> (ParameterID { "motionSync", 1 }, "Motion Sync",
                StringArray { "Free", "2 Bars", "1 Bar", "1/2", "1/4" }, 0));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "bloom", 1 }, "Bloom",
                NormalisableRange<float> (0, 1, .001f), .45f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drift", 1 }, "Drift",
                NormalisableRange<float> (0, 1, .001f), .32f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "shimmer", 1 }, "Shimmer",
                NormalisableRange<float> (0, 1, .001f), .18f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "space", 1 }, "Reverb Mix",
                NormalisableRange<float> (0, 1, .001f), .58f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Width",
                NormalisableRange<float> (0, 1.5f, .001f), .85f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "diffusion", 1 }, "Diffusion",
                NormalisableRange<float> (0, 1, .001f), .62f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "reverb", 1 }, "Reverb Decay",
                NormalisableRange<float> (0, .96f, .001f), .55f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                NormalisableRange<float> (-30, 6, .1f), 0.2f));
    return result;
}

SoapBubblesProcessor::SoapBubblesProcessor() : PluginBase ("Soap Bubbles", layout(), Kind::synth)
{
    tailSeconds = 14;
    for (int layer = 0; layer < 4; ++layer)
    {
        const auto prefix = "layer" + juce::String (layer + 1);
        morphParams[(size_t) layer] = apvts.getRawParameterValue (prefix + "Morph");
        levelParams[(size_t) layer] = apvts.getRawParameterValue (prefix + "Level");
        octaveParams[(size_t) layer] = apvts.getRawParameterValue (prefix + "Octave");
        detuneParams[(size_t) layer] = apvts.getRawParameterValue (prefix + "Detune");
        layerMotionParams[(size_t) layer] = apvts.getRawParameterValue (prefix + "Motion");
    }
    static constexpr const char* names[] {
        "Init - Gentle Orbit", "Pearl Cloud", "Rose Window", "Blue Hour",
        "Golden Film", "Cotton Cathedral", "Slow Aquarium", "Pastel Choir",
        "Moon Milk", "Glass Garden", "Cloud Nursery", "Morning Halo",
        "Polar Drift", "Velvet Current", "Satellite Sleep", "Tender Static",
        "Bubble Arcade", "Lemon Fizz", "Prism Sprites", "Candy Gravity",
        "Opal Keys", "Soft Focus", "Afterimage", "Daydream Engine",
        "Deep Bath", "Abyssal Bloom", "Distant Lanterns", "Night Aquarium",
        "Frozen Chapel", "Solar Foam", "Infinite Blush", "Eventide Bubbles"
    };
    auto makePreset = [] (const char* name, int index)
    {
        const int group = index / 4;
        const float mood = (float) (index % 4) / 3.0f;
        const float slow = juce::jlimit (0.0f, 1.0f, (float) group / 7.0f);
        FactoryPreset p { name, {
            { "attack", .12f + slow * 2.4f + mood * .28f },
            { "decay", .8f + slow * 3.2f },
            { "sustain", .68f + .25f * (1.0f - mood * .45f) },
            { "release", 1.5f + slow * 8.0f + mood * .7f },
            { "cutoff", 2100.0f + mood * 6100.0f + (group % 2) * 900.0f },
            { "resonance", .08f + mood * .28f },
            { "filterMotion", -.28f + mood * .85f },
            { "motionRate", .035f + .025f * (float) group + mood * .06f },
            { "motionSync", (float) ((index % 5 == 0) ? 2 : 0) },
            { "bloom", .26f + mood * .5f },
            { "drift", .16f + slow * .55f },
            { "shimmer", .04f + ((group == 4 || group == 6) ? .46f : mood * .24f) },
            { "space", .36f + slow * .48f },
            { "width", .62f + mood * .56f },
            { "diffusion", .42f + slow * .42f },
            { "reverb", .38f + slow * .43f },
            { "output", 0.0f }
        } };
        for (int layer = 0; layer < 4; ++layer)
        {
            const auto prefix = "layer" + juce::String (layer + 1);
            const float seed = std::fmod ((float) index * .37f + (float) layer * .73f, 1.0f);
            p.values.push_back ({ prefix + "Morph", std::fmod (mood * 1.4f + (float) layer * .78f + (float) group * .19f, 3.0f) });
            p.values.push_back ({ prefix + "Level", juce::jlimit (.08f, 1.0f, .78f - (float) layer * .13f + (seed - .5f) * .22f) });
            p.values.push_back ({ prefix + "Octave", (float) juce::jlimit (0, 4, 2 + ((index + layer * 2) % 5 == 0 ? 1 : 0) - (layer == 3 ? 1 : 0)) });
            p.values.push_back ({ prefix + "Detune", (seed - .5f) * (8.0f + slow * 28.0f) });
            p.values.push_back ({ prefix + "Motion", juce::jlimit (-1.0f, 1.0f, (seed - .5f) * (1.0f + slow)) });
        }
        return p;
    };
    for (int i = 0; i < 32; ++i)
        factoryPresets.push_back (makePreset (names[i], i));
    constexpr std::array<float, 32> calibratedOutput {{
            -0.4f, 0.6f, -0.6f, 0.0f, 1.3f, 1.3f, -0.1f, 2.9f,
            0.2f, 2.5f, 0.5f, 2.2f, 0.1f, -0.3f, 1.6f, 0.8f,
            0.5f, 0.6f, 1.9f, -1.5f, 1.3f, 0.0f, 1.0f, 1.9f,
            -0.8f, 1.4f, -1.3f, 0.7f, -1.0f, 0.3f, -0.7f, -0.1f
        }};
    for (size_t presetIndex = 0; presetIndex < factoryPresets.size(); ++presetIndex)
        for (auto& value : factoryPresets[presetIndex].values)
            if (value.first == "output")
                value.second = calibratedOutput[presetIndex];
    jassert (factoryPresets.size() == 32);
    jassert (validateFactoryPrograms().wasOk());
}

void SoapBubblesProcessor::prepareToPlay (double sampleRate, int)
{
    sr = juce::jmax (8000.0, sampleRate);
    voices = {};
    for (auto& voice : voices)
        voice.note = -1;
    pitchBend.fill (0);
    channelPressure.fill (0);
    channelTimbre.fill (0);
    sustainDown = false;
    ageCounter = 0;
    motionPhase = 0;
    fdnState = {};
    dcInput = {};
    dcOutput = {};
    scopeDivider = 0;

    static constexpr double delaySeconds[] { .0371, .0437, .0539, .0613 };
    for (int i = 0; i < 4; ++i)
    {
        diffusionLines[(size_t) i].data.assign ((size_t) std::ceil (sr * delaySeconds[i]), 0.0f);
        diffusionLines[(size_t) i].write = 0;
    }

    smoothersReady = false;
    pullParameters();
    for (int i = 0; i < 4; ++i)
    {
        auto initialise = [this] (juce::SmoothedValue<float>& smooth, float value)
        {
            smooth.reset (sr, .03);
            smooth.setCurrentAndTargetValue (value);
        };
        initialise (morphSmooth[(size_t) i], layerMorph[(size_t) i]);
        initialise (levelSmooth[(size_t) i], layerLevel[(size_t) i]);
        initialise (detuneSmooth[(size_t) i], layerDetune[(size_t) i]);
        initialise (layerMotionSmooth[(size_t) i], layerMotion[(size_t) i]);
    }
    const std::array<std::pair<juce::SmoothedValue<float>*, float>, 10> global {{
        { &cutoffSmooth, cutoff }, { &resonanceSmooth, resonance }, { &bloomSmooth, bloom },
        { &driftSmooth, drift }, { &shimmerSmooth, shimmer }, { &spaceSmooth, space },
        { &widthSmooth, width }, { &diffusionSmooth, diffusion }, { &reverbSmooth, reverb },
        { &outputSmooth, outputDb }
    }};
    for (auto [smooth, value] : global)
    {
        smooth->reset (sr, .04);
        smooth->setCurrentAndTargetValue (value);
    }
    smoothersReady = true;
}

void SoapBubblesProcessor::pullParameters()
{
    const auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    for (int i = 0; i < 4; ++i)
    {
        layerMorph[(size_t) i] = morphParams[(size_t) i]->load();
        layerLevel[(size_t) i] = levelParams[(size_t) i]->load();
        layerOctave[(size_t) i] = (int) octaveParams[(size_t) i]->load() - 2;
        layerDetune[(size_t) i] = detuneParams[(size_t) i]->load();
        layerMotion[(size_t) i] = layerMotionParams[(size_t) i]->load();
    }
    attack = get ("attack"); decay = get ("decay"); sustain = get ("sustain"); release = get ("release");
    cutoff = get ("cutoff"); resonance = get ("resonance"); filterMotion = get ("filterMotion");
    motionRate = get ("motionRate"); motionSync = (int) get ("motionSync");
    bloom = get ("bloom"); drift = get ("drift"); shimmer = get ("shimmer"); space = get ("space");
    width = get ("width"); diffusion = get ("diffusion"); reverb = get ("reverb"); outputDb = get ("output");
    if (! smoothersReady)
        return;
    for (int i = 0; i < 4; ++i)
    {
        morphSmooth[(size_t) i].setTargetValue (layerMorph[(size_t) i]);
        levelSmooth[(size_t) i].setTargetValue (layerLevel[(size_t) i]);
        detuneSmooth[(size_t) i].setTargetValue (layerDetune[(size_t) i]);
        layerMotionSmooth[(size_t) i].setTargetValue (layerMotion[(size_t) i]);
    }
    cutoffSmooth.setTargetValue (cutoff); resonanceSmooth.setTargetValue (resonance);
    bloomSmooth.setTargetValue (bloom); driftSmooth.setTargetValue (drift);
    shimmerSmooth.setTargetValue (shimmer); spaceSmooth.setTargetValue (space);
    widthSmooth.setTargetValue (width); diffusionSmooth.setTargetValue (diffusion);
    reverbSmooth.setTargetValue (reverb); outputSmooth.setTargetValue (outputDb);
}

SoapBubblesProcessor::Voice& SoapBubblesProcessor::allocateVoice()
{
    for (auto& voice : voices)
        if (voice.stage == EnvelopeStage::off)
            return voice;
    return *std::min_element (voices.begin(), voices.end(), [] (const auto& a, const auto& b)
    {
        if (a.keyDown != b.keyDown)
            return ! a.keyDown;
        return a.age < b.age;
    });
}

void SoapBubblesProcessor::handleMidi (const juce::MidiMessage& message)
{
    const int channelIndex = juce::jlimit (0, 15, message.getChannel() - 1);
    if (message.isNoteOn())
    {
        auto& voice = allocateVoice();
        voice = {};
        voice.note = message.getNoteNumber();
        voice.channel = message.getChannel();
        voice.velocity = message.getFloatVelocity();
        voice.keyDown = true;
        voice.stage = EnvelopeStage::attack;
        voice.age = ++ageCounter;
        voice.pan = ((float) ((voice.note * 7 + (int) voice.age * 3) % 23) / 11.0f - 1.0f);
        voice.pressure = channelPressure[(size_t) channelIndex];
        voice.timbre = channelTimbre[(size_t) channelIndex];
        for (int i = 0; i < 4; ++i)
        {
            voice.phase[(size_t) i] = std::fmod ((double) voice.note * .071 + (double) i * .193, 1.0);
            voice.morph[(size_t) i] = layerMorph[(size_t) i];
            voice.level[(size_t) i] = layerLevel[(size_t) i];
            voice.detune[(size_t) i] = layerDetune[(size_t) i];
            voice.motion[(size_t) i] = layerMotion[(size_t) i];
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
                    voice.stage = EnvelopeStage::release;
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
                voice.stage = EnvelopeStage::release;
            }
    }
    else if (message.isPitchWheel())
        pitchBend[(size_t) channelIndex] = (float) (message.getPitchWheelValue() - 8192) / 8192.0f;
    else if (message.isChannelPressure())
    {
        channelPressure[(size_t) channelIndex] = (float) message.getChannelPressureValue() / 127.0f;
        for (auto& voice : voices)
            if (voice.channel == message.getChannel())
                voice.pressure = channelPressure[(size_t) channelIndex];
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
            voice.stage = EnvelopeStage::off;
            voice.envelope = 0;
        }
        // Shared effects cannot separate channel histories. Clear them only
        // when no other channel still has an active voice.
        if (std::none_of (voices.begin(), voices.end(), [] (const auto& voice) { return voice.note >= 0; }))
        {
            for (auto& line : diffusionLines) std::fill (line.data.begin(), line.data.end(), 0.0f);
            fdnState = {}; dcInput = dcOutput = {};
        }
    }
    else if (message.isAllNotesOff())
    {
        for (auto& activeVoice : voices)
        {
            if (activeVoice.channel != message.getChannel()) continue;
            activeVoice.keyDown = false;
            activeVoice.sustained = sustainDown;
            if (activeVoice.sustained) continue;
            activeVoice.stage = EnvelopeStage::release;
        }
    }
    else if (message.isController())
    {
        if (message.getControllerNumber() == 1)
            modWheel = (float) message.getControllerValue() / 127.0f;
        else if (message.getControllerNumber() == 74)
        {
            channelTimbre[(size_t) channelIndex] = (float) message.getControllerValue() / 127.0f;
            for (auto& activeVoice : voices)
                if (activeVoice.channel == message.getChannel())
                    activeVoice.timbre = channelTimbre[(size_t) channelIndex];
        }
    }
}

float SoapBubblesProcessor::oscillator (double& phase, float hz, float morph) const noexcept
{
    const double increment = juce::jlimit (0.0, .45, (double) hz / sr);
    const float p = (float) phase;
    auto polyBlep = [] (float t, float dt)
    {
        if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
        if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
        return 0.0f;
    };
    const float dt = (float) increment;
    const float sine = std::sin (juce::MathConstants<float>::twoPi * p);
    const float triangle = 2.0f * std::abs (2.0f * p - 1.0f) - 1.0f;
    const float saw = 2.0f * p - 1.0f - polyBlep (p, dt);
    float pulse = p < .46f ? 1.0f : -1.0f;
    pulse += polyBlep (p, dt);
    float shifted = p - .46f;
    if (shifted < 0) shifted += 1.0f;
    pulse -= polyBlep (shifted, dt);
    const std::array<float, 4> waves { sine, triangle, saw, pulse };
    const float position = juce::jlimit (0.0f, 3.0f, morph);
    const int index = juce::jmin (2, (int) position);
    const float blend = position - (float) index;
    phase += increment;
    if (phase >= 1.0)
        phase -= 1.0;
    return waves[(size_t) index] + (waves[(size_t) index + 1] - waves[(size_t) index]) * blend;
}

float SoapBubblesProcessor::processFilter (Voice& voice, int channel, float input,
                                            float cutoffHz, float resonant) const noexcept
{
    const float safeCutoff = juce::jlimit (45.0f, (float) sr * .44f, cutoffHz);
    const float g = std::tan (juce::MathConstants<float>::pi * safeCutoff / (float) sr);
    const float k = 2.0f - juce::jlimit (0.0f, .92f, resonant) * 1.88f;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    auto& ic2 = voice.filterState[(size_t) channel];
    auto& ic1 = voice.filterBand[(size_t) channel];
    const float v3 = input - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;
    if (! std::isfinite (ic1) || ! std::isfinite (ic2))
        ic1 = ic2 = 0;
    return v2;
}

std::array<float, 2> SoapBubblesProcessor::processSpace (float left, float right) noexcept
{
    std::array<float, 4> taps {};
    for (int i = 0; i < 4; ++i)
    {
        auto& line = diffusionLines[(size_t) i];
        taps[(size_t) i] = line.data[(size_t) line.write];
    }
    const float feedback = .2f + reverbSmooth.getNextValue() * .68f;
    const float diffuse = diffusionSmooth.getNextValue();
    const std::array<float, 4> mixed {
        (taps[0] + taps[1] + taps[2] + taps[3]) * .5f,
        (taps[0] - taps[1] + taps[2] - taps[3]) * .5f,
        (taps[0] + taps[1] - taps[2] - taps[3]) * .5f,
        (taps[0] - taps[1] - taps[2] + taps[3]) * .5f
    };
    const std::array<float, 4> input {
        left + right * diffuse * .35f, right - left * diffuse * .31f,
        (left - right) * (.35f + diffuse * .2f), (left + right) * (.28f + diffuse * .22f)
    };
    for (int i = 0; i < 4; ++i)
    {
        auto& line = diffusionLines[(size_t) i];
        fdnState[(size_t) i] += .34f * (mixed[(size_t) i] - fdnState[(size_t) i]);
        line.data[(size_t) line.write] = protect (input[(size_t) i] + fdnState[(size_t) i] * feedback);
        if (++line.write >= (int) line.data.size())
            line.write = 0;
    }
    return { (taps[0] + taps[2] - taps[3] * .35f) * .58f,
             (taps[1] + taps[3] - taps[2] * .35f) * .58f };
}

float SoapBubblesProcessor::protect (float value) noexcept
{
    if (! std::isfinite (value))
        return 0;
    return std::tanh (value);
}

void SoapBubblesProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
{
    const int channels = juce::jmin (2, buffer.getNumChannels());
    float peak = 0, wetPeak = 0;
    std::array<float, 4> layerMeters {};
    for (int sample = start; sample < start + count; ++sample)
    {
        std::array<float, 4> targetMorph {}, targetLevel {}, targetDetune {}, targetMotion {};
        for (int layer = 0; layer < 4; ++layer)
        {
            targetMorph[(size_t) layer] = morphSmooth[(size_t) layer].getNextValue();
            targetLevel[(size_t) layer] = levelSmooth[(size_t) layer].getNextValue();
            targetDetune[(size_t) layer] = detuneSmooth[(size_t) layer].getNextValue();
            targetMotion[(size_t) layer] = layerMotionSmooth[(size_t) layer].getNextValue();
        }
        const float currentCutoff = cutoffSmooth.getNextValue();
        const float currentResonance = resonanceSmooth.getNextValue();
        const float currentBloom = bloomSmooth.getNextValue();
        const float currentDrift = driftSmooth.getNextValue();
        const float currentShimmer = shimmerSmooth.getNextValue();
        const float currentWidth = widthSmooth.getNextValue();
        const float smoothing = 1.0f - std::exp (-1.0f / (.018f * (float) sr));
        const float motion = (float) std::sin (motionPhase);
        float left = 0, right = 0;
        int active = 0;
        for (auto& voice : voices)
        {
            if (voice.stage == EnvelopeStage::off)
                continue;
            ++active;
            if (voice.stage == EnvelopeStage::attack)
            {
                voice.envelope += 1.0f / juce::jmax (1.0f, attack * (float) sr);
                if (voice.envelope >= 1.0f) { voice.envelope = 1.0f; voice.stage = EnvelopeStage::decay; }
            }
            else if (voice.stage == EnvelopeStage::decay)
            {
                voice.envelope += (sustain - voice.envelope) * (1.0f - std::exp (-5.0f / (decay * (float) sr)));
                if (std::abs (voice.envelope - sustain) < .0005f) { voice.envelope = sustain; voice.stage = EnvelopeStage::sustain; }
            }
            else if (voice.stage == EnvelopeStage::sustain)
                voice.envelope = sustain;
            else if (voice.stage == EnvelopeStage::release)
            {
                voice.envelope *= std::exp (-6.9f / (release * (float) sr));
                if (voice.envelope < .00005f)
                {
                    voice = {};
                    voice.note = -1;
                    voice.stage = EnvelopeStage::off;
                    continue;
                }
            }
            float voiceSample = 0;
            for (int layer = 0; layer < 4; ++layer)
            {
                voice.morph[(size_t) layer] += (targetMorph[(size_t) layer] - voice.morph[(size_t) layer]) * smoothing;
                voice.level[(size_t) layer] += (targetLevel[(size_t) layer] - voice.level[(size_t) layer]) * smoothing;
                voice.detune[(size_t) layer] += (targetDetune[(size_t) layer] - voice.detune[(size_t) layer]) * smoothing;
                voice.motion[(size_t) layer] += (targetMotion[(size_t) layer] - voice.motion[(size_t) layer]) * smoothing;
                const float layerLfo = (float) std::sin (motionPhase * (1.0 + layer * .117) + layer * 1.73 + voice.note * .031);
                const float cents = voice.detune[(size_t) layer]
                                  + pitchBend[(size_t) juce::jlimit (0, 15, voice.channel - 1)] * 200.0f
                                  + layerLfo * voice.motion[(size_t) layer] * (7.0f + currentDrift * 25.0f);
                const float midi = (float) voice.note + (float) layerOctave[(size_t) layer] * 12.0f + cents / 100.0f;
                const float hz = 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
                const float animatedMorph = juce::jlimit (0.0f, 3.0f, voice.morph[(size_t) layer]
                                           + layerLfo * voice.motion[(size_t) layer] * (.08f + currentDrift * .24f));
                float layerSample = oscillator (voice.phase[(size_t) layer], hz, animatedMorph);
                if (currentShimmer > .001f)
                {
                    double shimmerPhase = std::fmod (voice.phase[(size_t) layer] * 2.0, 1.0);
                    layerSample += (float) std::sin (juce::MathConstants<double>::twoPi * shimmerPhase)
                                 * currentShimmer * (layer >= 2 ? .25f : .1f);
                }
                const float contribution = layerSample * voice.level[(size_t) layer];
                voiceSample += contribution;
                layerMeters[(size_t) layer] = juce::jmax (layerMeters[(size_t) layer], std::abs (contribution * voice.envelope));
            }
            voiceSample *= voice.envelope * (.28f + voice.velocity * .72f) * .24f;
            const float envelopeBrightness = .38f + voice.envelope * (.3f + currentBloom * .75f);
            const float expressionBrightness = 1.0f + voice.pressure * 1.8f + voice.timbre * 1.2f + modWheel * .9f;
            const float movingCutoff = currentCutoff * envelopeBrightness * expressionBrightness
                                     * std::pow (2.0f, filterMotion * motion * 1.6f);
            const float pan = juce::jlimit (-.95f, .95f, voice.pan * currentWidth);
            const float leftGain = std::sqrt (.5f * (1.0f - pan));
            const float rightGain = std::sqrt (.5f * (1.0f + pan));
            left += processFilter (voice, 0, voiceSample * leftGain, movingCutoff, currentResonance);
            right += processFilter (voice, 1, voiceSample * rightGain, movingCutoff * 1.006f, currentResonance);
        }
        if (active > 1)
        {
            const float normalise = 1.0f / std::sqrt ((float) active);
            left *= normalise;
            right *= normalise;
        }
        const auto wet = processSpace (left, right);
        const float wetMix = spaceSmooth.getNextValue();
        left = left * (1.0f - wetMix * .42f) + wet[0] * wetMix;
        right = right * (1.0f - wetMix * .42f) + wet[1] * wetMix;
        wetPeak = juce::jmax (wetPeak, juce::jmax (std::abs (wet[0]), std::abs (wet[1])));
        const float output = juce::Decibels::decibelsToGain (outputSmooth.getNextValue());
        blockWetPeak = juce::jmax (blockWetPeak,
                                   juce::jmax (std::abs (wet[0]), std::abs (wet[1])) * wetMix * output);
        const std::array<float, 2> preDc { left * output, right * output };
        for (int channel = 0; channel < channels; ++channel)
        {
            const float dc = preDc[(size_t) channel] - dcInput[(size_t) channel] + outputDcCoefficient() * dcOutput[(size_t) channel];
            dcInput[(size_t) channel] = preDc[(size_t) channel];
            dcOutput[(size_t) channel] = dc;
            const float rendered = protect (dc);
            buffer.setSample (channel, sample, rendered);
            peak = juce::jmax (peak, std::abs (rendered));
        }
        if (channels == 1)
            dcInput[1] = dcOutput[1] = 0;
        if (++scopeDivider >= 8)
        {
            scopeDivider = 0;
            const int index = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((index + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
            uiScope[(size_t) index].store (channels > 0 ? buffer.getSample (0, sample) : 0);
        }
        const double hz = motionSync == 0 ? motionRate
            : (currentBpm / 60.0) / std::array<double, 5> { 1, 8, 4, 2, 1 }[(size_t) motionSync];
        motionPhase += juce::MathConstants<double>::twoPi * hz / sr;
        if (motionPhase >= juce::MathConstants<double>::twoPi)
            motionPhase -= juce::MathConstants<double>::twoPi;
        uiActiveVoices.store (active);
    }
    for (int layer = 0; layer < 4; ++layer)
        uiLayerEnergy[(size_t) layer].store (juce::jlimit (0.0f, 1.0f, layerMeters[(size_t) layer] * 2.5f));
    uiMotion.store ((float) (.5 + .5 * std::sin (motionPhase)));
    uiWetEnergy.store (juce::jlimit (0.0f, 1.0f, wetPeak * 3.0f));
    // Display only: gathered here, published at the end of the block.
    for (int layer = 0; layer < 4; ++layer)
        blockLayerPeak[(size_t) layer] = juce::jmax (blockLayerPeak[(size_t) layer], layerMeters[(size_t) layer]);
    blockOutPeak = juce::jmax (blockOutPeak, peak);
}

void SoapBubblesProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    pullParameters();
    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition())
            if (const auto bpm = position->getBpm())
                currentBpm = juce::jlimit (20.0, 400.0, *bpm);
    buffer.clear();
    blockLayerPeak = {};
    blockOutPeak = blockWetPeak = 0;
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

    // What the editor draws: the voices as they stand, and this block's peaks.
    for (size_t index = 0; index < voices.size(); ++index)
    {
        const auto& voice = voices[index];
        const bool sounding = voice.stage != EnvelopeStage::off && voice.note >= 0;
        uiVoiceNote[index].store (sounding ? voice.note + 1 : 0, std::memory_order_relaxed);
        uiVoiceHeld[index].store (sounding && (voice.keyDown || voice.sustained) ? 1 : 0, std::memory_order_relaxed);
        uiVoiceEnvelope[index].store (sounding ? voice.envelope : 0.0f, std::memory_order_relaxed);
    }
    uiActiveVoices.store ((int) std::count_if (voices.begin(), voices.end(), [] (const auto& voice)
                              { return voice.stage != EnvelopeStage::off && voice.note >= 0; }));
    for (size_t layer = 0; layer < 4; ++layer)
        uiLayerPeak[layer].store (blockLayerPeak[layer], std::memory_order_relaxed);
    uiOutPeak.store (blockOutPeak, std::memory_order_relaxed);
    uiWetPeak.store (blockWetPeak, std::memory_order_relaxed);
}

juce::AudioProcessorEditor* SoapBubblesProcessor::createEditor()
{
    return new SoapBubblesEditor (*this);
}
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::SoapBubblesProcessor();
}
#endif
