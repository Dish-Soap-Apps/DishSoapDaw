#include "DroneMachine.h"
#include "DroneMachineEditor.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dishsoap
{
using APVTS = juce::AudioProcessorValueTreeState;

APVTS::ParameterLayout DroneMachineProcessor::layout()
{
    using namespace juce;
    APVTS::ParameterLayout result;
    constexpr bool defaultOn[] { true, true, true, true };
    constexpr int defaultTexture[] { 0, 1, 4, 5 };
    constexpr float defaultTune[] { 0, 7, 12, -12 };
    constexpr float defaultFine[] { 0, 3, -5, 8 };
    constexpr float defaultLevel[] { .72f, .52f, .38f, .24f };
    constexpr float defaultMotion[] { .22f, .31f, .18f, .4f };
    constexpr int defaultRatio[] { 3, 4, 2, 5 };
    constexpr float defaultCross[] { .18f, .22f, .15f, .28f };
    for (int i = 0; i < 4; ++i)
    {
        const auto prefix = "engine" + String (i + 1);
        result.add (std::make_unique<AudioParameterBool> (ParameterID { prefix + "On", 1 },
                    "Engine " + String (i + 1) + " On", defaultOn[i]));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { prefix + "Texture", 1 },
                    "Engine " + String (i + 1) + " Texture",
                    StringArray { "Sine", "Triangle", "Saw", "Pulse", "Formant", "Dust" }, defaultTexture[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Tune", 1 },
                    "Engine " + String (i + 1) + " Interval",
                    NormalisableRange<float> (-24, 24, .01f), defaultTune[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Fine", 1 },
                    "Engine " + String (i + 1) + " Fine",
                    NormalisableRange<float> (-50, 50, .1f), defaultFine[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Level", 1 },
                    "Engine " + String (i + 1) + " Level",
                    NormalisableRange<float> (0, 1, .001f), defaultLevel[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Motion", 1 },
                    "Engine " + String (i + 1) + " Motion",
                    NormalisableRange<float> (-1, 1, .001f), defaultMotion[i]));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { prefix + "Ratio", 1 },
                    "Engine " + String (i + 1) + " Motion Speed",
                    StringArray { "1/5", "1/4", "1/3", "1/2", "2/3", "1", "3/2", "2", "3", "4" },
                    defaultRatio[i]));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { prefix + "Cross", 1 },
                    "Engine " + String (i + 1) + " Cross Feed",
                    NormalisableRange<float> (0, 1, .001f), defaultCross[i]));
    }
    result.add (std::make_unique<AudioParameterInt> (ParameterID { "baseNote", 1 }, "Base Note", 24, 84, 48));
    result.add (std::make_unique<AudioParameterChoice> (ParameterID { "anchorMode", 1 }, "MIDI Anchor Priority",
                StringArray { "Last", "Low", "High" }, 0));
    result.add (std::make_unique<AudioParameterBool> (ParameterID { "anchorHold", 1 }, "Hold Last Anchor", true));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "anchorGlide", 1 }, "Anchor Glide",
                NormalisableRange<float> (.002f, 8, .001f, .35f), .4f));
    result.add (std::make_unique<AudioParameterChoice> (ParameterID { "scale", 1 }, "Tuning Grid",
                StringArray { "Free", "Chromatic", "Major", "Minor", "Pentatonic", "Fifths" }, 1));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionRate", 1 }, "Motion Rate",
                NormalisableRange<float> (.005f, 2, .001f, .33f), .045f));
    result.add (std::make_unique<AudioParameterChoice> (ParameterID { "motionSync", 1 }, "Motion Clock",
                StringArray { "Free", "Host" }, 0));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motionDepth", 1 }, "Motion Depth",
                NormalisableRange<float> (0, 1, .001f), .42f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "crossFeedback", 1 }, "Cross Feedback",
                NormalisableRange<float> (0, .92f, .001f), .32f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "colour", 1 }, "Resonant Colour",
                NormalisableRange<float> (70, 18000, 1, .32f), 2600));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Colour Resonance",
                NormalisableRange<float> (0, .92f, .001f), .28f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Valve Drive",
                NormalisableRange<float> (0, 1, .001f), .18f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "orbit", 1 }, "Stereo Orbit",
                NormalisableRange<float> (0, 1.5f, .001f), .72f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "space", 1 }, "Reverb Mix",
                NormalisableRange<float> (0, 1, .001f), .48f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "diffusion", 1 }, "Reverb Decay",
                NormalisableRange<float> (0, .95f, .001f), .56f));
    result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
                NormalisableRange<float> (-30, 6, .1f), -1.2f));
    result.add (std::make_unique<AudioParameterBool> (ParameterID { "silence", 1 }, "Emergency Silence", false));
    // Appended last so the index of every earlier parameter (which project
    // automation refers to) is unchanged.
    result.add (std::make_unique<AudioParameterChoice> (ParameterID { "playMode", 1 }, "Play",
                StringArray { "While notes are held", "Always" }, 0));
    return result;
}

DroneMachineProcessor::DroneMachineProcessor()
    : PluginBase ("Dish Soap Drone Machine", layout(), Kind::synth)
{
    tailSeconds = 12;
    for (int engine = 0; engine < 4; ++engine)
    {
        const auto prefix = "engine" + juce::String (engine + 1);
        onParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "On");
        textureParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Texture");
        tuneParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Tune");
        fineParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Fine");
        levelParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Level");
        engineMotionParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Motion");
        ratioParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Ratio");
        crossParams[(size_t) engine] = apvts.getRawParameterValue (prefix + "Cross");
    }
    static constexpr const char* names[] {
        "Init - Listening Post", "Deep Carrier", "Fifth Beacon", "Polar Receiver",
        "Valve Horizon", "Moon Relay", "Tectonic Choir", "Copper Weather",
        "Submerged Station", "Dust Observatory", "Magnetic Dawn", "Slow Telegraph",
        "Ion Cathedral", "Arctic Numbers", "Night Transmitter", "Black Glass",
        "Harmonic Survey", "Minor Latitude", "Pentatonic Fog", "Fifths Laboratory",
        "Solar Seance", "Mechanical Aurora", "Longwave Bloom", "Orbital Bells",
        "Fault Line", "Ghost Current", "Red Warning", "Frozen Dynamo",
        "Infinite Corridor", "Event Horizon", "Machine Dream", "Last Signal"
    };
    constexpr std::array<std::array<float, 4>, 8> tunings {{
        {{ 0, 7, 12, -12 }}, {{ 0, 12, -12, 24 }}, {{ 0, 7, 19, -5 }}, {{ 0, 5, 12, -19 }},
        {{ 0, 3, 10, -12 }}, {{ 0, 4, 11, -8 }}, {{ 0, 2, 7, -17 }}, {{ 0, 9, 14, -10 }}
    }};
    auto makePreset = [&tunings] (const char* name, int index)
    {
        const int group = index / 4;
        const float variant = (float) (index % 4) / 3.0f;
        const float darkness = (float) group / 7.0f;
        FactoryPreset preset { name, {
            { "baseNote", (float) (36 + (index % 5) * 3) },
            { "anchorMode", (float) (index % 3) },
            { "anchorHold", index % 4 == 3 ? 0.0f : 1.0f },
            { "anchorGlide", .08f + darkness * 2.8f + variant * .3f },
            { "scale", (float) (index % 6) },
            { "motionRate", .012f + darkness * .12f + variant * .035f },
            { "motionSync", index % 5 == 0 ? 1.0f : 0.0f },
            { "motionDepth", .18f + darkness * .64f },
            { "crossFeedback", .12f + variant * .48f + darkness * .12f },
            { "colour", 550.0f + variant * 4400.0f + (1.0f - darkness) * 1900.0f },
            { "resonance", .12f + darkness * .55f },
            { "drive", .05f + variant * .48f + darkness * .22f },
            { "orbit", .3f + variant * .85f },
            { "space", .25f + darkness * .6f },
            { "diffusion", .34f + darkness * .48f },
            { "output", 0.0f },
            { "silence", 0.0f }
        } };
        for (int engine = 0; engine < 4; ++engine)
        {
            const auto prefix = "engine" + juce::String (engine + 1);
            const float seed = std::fmod ((float) index * .347f + (float) engine * .613f, 1.0f);
            preset.values.push_back ({ prefix + "On", (engine == 3 && index % 7 == 0) ? 0.0f : 1.0f });
            preset.values.push_back ({ prefix + "Texture", (float) ((index + engine * 2) % 6) });
            preset.values.push_back ({ prefix + "Tune", tunings[(size_t) group][(size_t) engine] });
            preset.values.push_back ({ prefix + "Fine", (seed - .5f) * (8.0f + darkness * 54.0f) });
            preset.values.push_back ({ prefix + "Level", juce::jlimit (.1f, .92f,
                                      .7f - (float) engine * .105f + (seed - .5f) * .18f) });
            preset.values.push_back ({ prefix + "Motion", (seed - .5f) * (1.1f + darkness * .8f) });
            preset.values.push_back ({ prefix + "Ratio", (float) ((index + engine * 2) % 10) });
            preset.values.push_back ({ prefix + "Cross", .08f + seed * (.32f + darkness * .42f) });
        }
        return preset;
    };
    for (int i = 0; i < 32; ++i)
        factoryPresets.push_back (makePreset (names[i], i));
    constexpr std::array<float, 32> calibratedOutput {{
            1.0f, -1.6f, -1.6f, -0.9f, 0.4f, -0.5f, -1.2f, 0.5f,
            0.1f, -1.2f, -0.9f, -0.1f, 0.0f, -0.5f, 0.0f, -1.0f,
            -0.5f, 0.2f, -1.4f, -2.4f, -1.3f, -0.9f, -1.7f, -1.5f,
            -2.4f, -2.0f, -0.8f, -2.5f, -1.6f, -1.1f, -1.8f, -3.7f
        }};
    for (size_t presetIndex = 0; presetIndex < factoryPresets.size(); ++presetIndex)
        for (auto& value : factoryPresets[presetIndex].values)
            if (value.first == "output")
                value.second = calibratedOutput[presetIndex];
    jassert (factoryPresets.size() == 32);
    jassert (validateFactoryPrograms().wasOk());
}

void DroneMachineProcessor::prepareToPlay (double sampleRate, int)
{
    sr = juce::jmax (8000.0, sampleRate);
    held.fill (false);
    sustained.fill (false);
    heldCount = sustainedCount = 0;
    sustainDown = false;
    // Linear fades: 0.15 s in, 3 s out - a drone swells and dies away, and a
    // linear fall reaches true silence instead of decaying forever.
    gateRise = (float) (1.0 / (0.15 * sr));
    gateFall = (float) (1.0 / (3.0 * sr));
    gate = (int) apvts.getRawParameterValue ("playMode")->load() == 1 ? 1.0f : 0.0f;
    noteOrder.fill (0);
    orderCounter = 0;
    pitchBend = pressure = modWheel = 0;
    engines = {};
    for (int i = 0; i < 4; ++i)
    {
        engines[(size_t) i].phase = std::fmod (.137 * (i + 1), 1.0);
        engines[(size_t) i].subPhase = std::fmod (.271 * (i + 1), 1.0);
        engines[(size_t) i].motionPhase = juce::MathConstants<double>::twoPi * i / 4.0;
        engines[(size_t) i].random = 0x9e3779b9u ^ ((std::uint32_t) i + 1u) * 0x85ebca6bu;
    }
    crossState = {};
    colourFilter = {};
    spaceState = {};
    dcInput = {};
    dcOutput = {};
    feedbackCleared = false;
    scopeDivider = 0;

    static constexpr double delaySeconds[] { .0473, .0599, .0719, .0893 };
    for (int i = 0; i < 4; ++i)
    {
        spaceLines[(size_t) i].data.assign ((size_t) std::ceil (sr * delaySeconds[i]), 0.0f);
        spaceLines[(size_t) i].write = 0;
    }

    smoothersReady = false;
    pullParameters();
    anchorCurrent = anchorTarget = (float) baseNote;
    anchorSmooth.reset (sr, anchorGlide);
    anchorSmooth.setCurrentAndTargetValue (anchorCurrent);
    const auto initialise = [this] (juce::SmoothedValue<float>& smooth, float value, double seconds)
    {
        smooth.reset (sr, seconds);
        smooth.setCurrentAndTargetValue (value);
    };
    for (int i = 0; i < 4; ++i)
    {
        initialise (tuneSmooth[(size_t) i], engineTune[(size_t) i], .03);
        initialise (fineSmooth[(size_t) i], engineFine[(size_t) i], .03);
        initialise (levelSmooth[(size_t) i], engineOn[(size_t) i] ? engineLevel[(size_t) i] : 0.0f, .04);
        initialise (motionSmooth[(size_t) i], engineMotion[(size_t) i], .04);
        initialise (crossSmooth[(size_t) i], engineCross[(size_t) i], .04);
    }
    const std::array<std::pair<juce::SmoothedValue<float>*, float>, 11> values {{
        { &motionDepthSmooth, motionDepth }, { &feedbackSmooth, crossFeedback },
        { &colourSmooth, colour }, { &resonanceSmooth, resonance }, { &driveSmooth, drive },
        { &orbitSmooth, orbit }, { &spaceSmooth, space }, { &diffusionSmooth, diffusion },
        { &outputSmooth, outputDb }, { &silenceSmooth, emergencySilence ? 0.0f : 1.0f },
        { &anchorSmooth, anchorCurrent }
    }};
    for (auto [smooth, value] : values)
        initialise (*smooth, value, smooth == &silenceSmooth ? .018 : .04);
    anchorSmooth.reset (sr, anchorGlide);
    anchorSmooth.setCurrentAndTargetValue (anchorCurrent);
    smoothersReady = true;
}

void DroneMachineProcessor::pullParameters()
{
    const auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    playMode = (int) get ("playMode");
    for (int i = 0; i < 4; ++i)
    {
        engineOn[(size_t) i] = onParams[(size_t) i]->load() > .5f;
        engineTexture[(size_t) i] = (int) textureParams[(size_t) i]->load();
        engineTune[(size_t) i] = tuneParams[(size_t) i]->load();
        engineFine[(size_t) i] = fineParams[(size_t) i]->load();
        engineLevel[(size_t) i] = levelParams[(size_t) i]->load();
        engineMotion[(size_t) i] = engineMotionParams[(size_t) i]->load();
        engineRatio[(size_t) i] = (int) ratioParams[(size_t) i]->load();
        engineCross[(size_t) i] = crossParams[(size_t) i]->load();
    }
    baseNote = (int) get ("baseNote");
    anchorMode = (int) get ("anchorMode");
    anchorHold = get ("anchorHold") > .5f;
    anchorGlide = get ("anchorGlide");
    scale = (int) get ("scale");
    motionRate = get ("motionRate");
    motionSync = (int) get ("motionSync");
    motionDepth = get ("motionDepth");
    crossFeedback = get ("crossFeedback");
    colour = get ("colour");
    resonance = get ("resonance");
    drive = get ("drive");
    orbit = get ("orbit");
    space = get ("space");
    diffusion = get ("diffusion");
    outputDb = get ("output");
    emergencySilence = get ("silence") > .5f;
    if (! smoothersReady)
        return;
    for (int i = 0; i < 4; ++i)
    {
        tuneSmooth[(size_t) i].setTargetValue (engineTune[(size_t) i]);
        fineSmooth[(size_t) i].setTargetValue (engineFine[(size_t) i]);
        levelSmooth[(size_t) i].setTargetValue (engineOn[(size_t) i] ? engineLevel[(size_t) i] : 0.0f);
        motionSmooth[(size_t) i].setTargetValue (engineMotion[(size_t) i]);
        crossSmooth[(size_t) i].setTargetValue (engineCross[(size_t) i]);
    }
    motionDepthSmooth.setTargetValue (motionDepth);
    feedbackSmooth.setTargetValue (crossFeedback);
    colourSmooth.setTargetValue (colour);
    resonanceSmooth.setTargetValue (resonance);
    driveSmooth.setTargetValue (drive);
    orbitSmooth.setTargetValue (orbit);
    spaceSmooth.setTargetValue (space);
    diffusionSmooth.setTargetValue (diffusion);
    outputSmooth.setTargetValue (outputDb);
    silenceSmooth.setTargetValue (emergencySilence ? 0.0f : 1.0f);
    if (! std::any_of (held.begin(), held.end(), [] (bool down) { return down; }) && ! anchorHold)
    {
        anchorTarget = (float) baseNote;
        anchorSmooth.setTargetValue (anchorTarget);
    }
}

int DroneMachineProcessor::selectedAnchor() const noexcept
{
    int selected = -1;
    std::uint32_t newest = 0;
    for (int note = 0; note < 128; ++note)
    {
        if (! held[(size_t) note])
            continue;
        if (anchorMode == 1 && (selected < 0 || note < selected))
            selected = note;
        else if (anchorMode == 2 && note > selected)
            selected = note;
        else if (anchorMode == 0 && noteOrder[(size_t) note] >= newest)
        {
            newest = noteOrder[(size_t) note];
            selected = note;
        }
    }
    return selected;
}

void DroneMachineProcessor::handleMidi (const juce::MidiMessage& message)
{
    if (message.isNoteOn())
    {
        const int note = message.getNoteNumber();
        if (! held[(size_t) note]) ++heldCount;
        held[(size_t) note] = true;
        noteOrder[(size_t) note] = ++orderCounter;
        anchorTarget = (float) selectedAnchor();
        anchorSmooth.setTargetValue (anchorTarget);
    }
    else if (message.isNoteOff())
    {
        const int note = message.getNoteNumber();
        if (held[(size_t) note])
        {
            --heldCount;
            if (sustainDown && ! sustained[(size_t) note])
            {
                sustained[(size_t) note] = true;
                ++sustainedCount;
            }
        }
        held[(size_t) note] = false;
        const int anchor = selectedAnchor();
        if (anchor >= 0 || ! anchorHold)
        {
            anchorTarget = (float) (anchor >= 0 ? anchor : baseNote);
            anchorSmooth.setTargetValue (anchorTarget);
        }
    }
    else if (message.isPitchWheel())
        pitchBend = (float) (message.getPitchWheelValue() - 8192) / 8192.0f;
    else if (message.isChannelPressure())
        pressure = (float) message.getChannelPressureValue() / 127.0f;
    else if (message.isSustainPedalOn())
        sustainDown = true;
    else if (message.isSustainPedalOff())
    {
        sustainDown = false;
        sustained.fill (false);
        sustainedCount = 0;
    }
    else if (message.isAllNotesOff() || message.isAllSoundOff())
    {
        held.fill (false);
        sustained.fill (false);
        heldCount = sustainedCount = 0;
        sustainDown = false;
        if (! anchorHold)
        {
            anchorTarget = (float) baseNote;
            anchorSmooth.setTargetValue (anchorTarget);
        }
    }
    else if (message.isController() && message.getControllerNumber() == 1)
        modWheel = (float) message.getControllerValue() / 127.0f;
}

float DroneMachineProcessor::quantizedTune (float semitones) const noexcept
{
    if (scale == 0)
        return semitones;
    const int rounded = (int) std::round (semitones);
    if (scale == 1)
        return (float) rounded;
    static constexpr std::array<std::array<int, 7>, 4> degrees {{
        {{ 0, 2, 4, 5, 7, 9, 11 }},
        {{ 0, 2, 3, 5, 7, 8, 10 }},
        {{ 0, 2, 4, 7, 9, 12, 12 }},
        {{ 0, 7, 12, 12, 12, 12, 12 }}
    }};
    const auto& allowed = degrees[(size_t) juce::jlimit (0, 3, scale - 2)];
    float best = 0;
    float bestDistance = std::numeric_limits<float>::max();
    const int octave = (int) std::floor (semitones / 12.0f);
    for (int octaveOffset = -1; octaveOffset <= 1; ++octaveOffset)
        for (int degree : allowed)
        {
            const float candidate = (float) ((octave + octaveOffset) * 12 + degree);
            const float distance = std::abs (candidate - semitones);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = candidate;
            }
        }
    return best;
}

float DroneMachineProcessor::renderEngine (int index, float hz, float motion, float driveAmount) noexcept
{
    auto& engine = engines[(size_t) index];
    const double increment = juce::jlimit (0.0, .45, (double) hz / sr);
    const float phase = (float) engine.phase;
    const float dt = (float) increment;
    auto polyBlep = [] (float t, float delta)
    {
        if (t < delta) { t /= delta; return t + t - t * t - 1.0f; }
        if (t > 1.0f - delta) { t = (t - 1.0f) / delta; return t * t + t + t + 1.0f; }
        return 0.0f;
    };
    const float sine = std::sin (juce::MathConstants<float>::twoPi * phase);
    float value = sine;
    switch (engineTexture[(size_t) index])
    {
        case 1: value = 2.0f * std::abs (2.0f * phase - 1.0f) - 1.0f; break;
        case 2: value = 2.0f * phase - 1.0f - polyBlep (phase, dt); break;
        case 3:
        {
            value = phase < .42f + motion * .08f ? 1.0f : -1.0f;
            value += polyBlep (phase, dt);
            float shifted = phase - (.42f + motion * .08f);
            if (shifted < 0) shifted += 1.0f;
            value -= polyBlep (shifted, dt);
            break;
        }
        case 4:
            value = sine + .42f * std::sin (juce::MathConstants<float>::twoPi * phase * 2.0f + motion)
                         + .2f * std::sin (juce::MathConstants<float>::twoPi * phase * 3.0f - motion * 1.7f);
            value *= .68f;
            break;
        case 5:
        {
            engine.noiseCounter += (float) increment;
            if (engine.noiseCounter >= 1.0f)
            {
                engine.noiseCounter -= 1.0f;
                engine.random ^= engine.random << 13;
                engine.random ^= engine.random >> 17;
                engine.random ^= engine.random << 5;
                engine.noiseTarget = (float) (engine.random & 0xffffu) / 32767.5f - 1.0f;
            }
            engine.noise += (engine.noiseTarget - engine.noise) * juce::jmin (1.0f, dt * 6.0f);
            value = engine.noise * .72f + sine * .28f;
            break;
        }
        default: break;
    }
    engine.phase += increment;
    if (engine.phase >= 1.0)
        engine.phase -= 1.0;
    engine.subPhase += increment * .5;
    if (engine.subPhase >= 1.0)
        engine.subPhase -= 1.0;
    value += (float) std::sin (juce::MathConstants<double>::twoPi * engine.subPhase) * .08f;
    return std::tanh (value * (1.0f + driveAmount * 3.5f)) / (1.0f + driveAmount * .7f);
}

float DroneMachineProcessor::filter (FilterState& state, float input, float cutoffHz, float resonant) const noexcept
{
    const float safeCutoff = juce::jlimit (35.0f, (float) sr * .44f, cutoffHz);
    const float g = std::tan (juce::MathConstants<float>::pi * safeCutoff / (float) sr);
    const float k = 2.0f - juce::jlimit (0.0f, .92f, resonant) * 1.88f;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    const float v3 = input - state.ic2;
    const float v1 = a1 * state.ic1 + a2 * v3;
    const float v2 = state.ic2 + a2 * state.ic1 + a3 * v3;
    state.ic1 = 2.0f * v1 - state.ic1;
    state.ic2 = 2.0f * v2 - state.ic2;
    if (! std::isfinite (state.ic1) || ! std::isfinite (state.ic2))
        state = {};
    return v2;
}

std::array<float, 2> DroneMachineProcessor::processSpace (float left, float right) noexcept
{
    if (emergencySilence)
        return {};
    std::array<float, 4> taps {};
    for (int i = 0; i < 4; ++i)
    {
        auto& line = spaceLines[(size_t) i];
        taps[(size_t) i] = line.data[(size_t) line.write];
    }
    const std::array<float, 4> matrix {
        (taps[0] + taps[1] + taps[2] + taps[3]) * .5f,
        (taps[0] - taps[1] + taps[2] - taps[3]) * .5f,
        (taps[0] + taps[1] - taps[2] - taps[3]) * .5f,
        (taps[0] - taps[1] - taps[2] + taps[3]) * .5f
    };
    const float feedback = .18f + diffusionSmooth.getNextValue() * .72f;
    const std::array<float, 4> input {
        left + right * .25f, right - left * .23f, (left - right) * .38f, (left + right) * .31f
    };
    for (int i = 0; i < 4; ++i)
    {
        auto& line = spaceLines[(size_t) i];
        spaceState[(size_t) i] += .26f * (matrix[(size_t) i] - spaceState[(size_t) i]);
        line.data[(size_t) line.write] = protect (input[(size_t) i] + spaceState[(size_t) i] * feedback);
        if (++line.write >= (int) line.data.size())
            line.write = 0;
    }
    return { (taps[0] + taps[2] - taps[3] * .3f) * .52f,
             (taps[1] + taps[3] - taps[2] * .3f) * .52f };
}

void DroneMachineProcessor::clearFeedback() noexcept
{
    crossState = {};
    spaceState = {};
    colourFilter = {};
    dcInput = {};
    dcOutput = {};
    for (auto& line : spaceLines)
    {
        std::fill (line.data.begin(), line.data.end(), 0.0f);
        line.write = 0;
    }
}

float DroneMachineProcessor::protect (float value) noexcept
{
    return std::isfinite (value) ? std::tanh (value) : 0.0f;
}

void DroneMachineProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
{
    const int channels = juce::jmin (2, buffer.getNumChannels());
    static constexpr std::array<double, 10> ratios { .2, .25, 1.0 / 3.0, .5, 2.0 / 3.0, 1, 1.5, 2, 3, 4 };
    std::array<float, 4> meter {};
    float feedbackMeter = 0, masterMeter = 0;
    for (int sample = start; sample < start + count; ++sample)
    {
        anchorCurrent = anchorSmooth.getNextValue();
        const bool sounding = playMode == 1 || heldCount > 0 || sustainedCount > 0;
        gate = sounding ? std::min (1.0f, gate + gateRise) : std::max (0.0f, gate - gateFall);
        const float globalMotionDepth = motionDepthSmooth.getNextValue() * (1.0f + modWheel * .75f);
        const float globalFeedback = feedbackSmooth.getNextValue();
        const float currentDrive = driveSmooth.getNextValue();
        const float currentOrbit = orbitSmooth.getNextValue();
        float left = 0, right = 0;
        for (int i = 0; i < 4; ++i)
        {
            auto& engine = engines[(size_t) i];
            const float localMotion = (float) std::sin (engine.motionPhase);
            const float movingTune = quantizedTune (tuneSmooth[(size_t) i].getNextValue())
                                   + localMotion * motionSmooth[(size_t) i].getNextValue() * globalMotionDepth * 2.5f;
            const float midi = anchorCurrent + movingTune + fineSmooth[(size_t) i].getNextValue() / 100.0f
                             + pitchBend * 2.0f;
            const float hz = 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
            const float raw = renderEngine (i, hz, localMotion, currentDrive);
            const int source = (i + 3) % 4;
            const float localCross = crossSmooth[(size_t) i].getNextValue();
            const float crossed = raw + crossState[(size_t) source] * localCross * globalFeedback;
            crossState[(size_t) i] = emergencySilence ? 0.0f : protect (crossed);
            const float level = levelSmooth[(size_t) i].getNextValue();
            const float engineSample = crossState[(size_t) i] * level * .34f * gate;
            const float pan = juce::jlimit (-.96f, .96f,
                (float) std::sin (engine.motionPhase + i * juce::MathConstants<double>::halfPi)
                * currentOrbit * .64f);
            left += engineSample * std::sqrt (.5f * (1.0f - pan));
            right += engineSample * std::sqrt (.5f * (1.0f + pan));
            meter[(size_t) i] = juce::jmax (meter[(size_t) i], std::abs (engineSample));
            feedbackMeter = juce::jmax (feedbackMeter, std::abs (crossState[(size_t) i]));
            const double baseHz = motionSync == 0 ? motionRate : (currentBpm / 60.0) * motionRate;
            engine.motionPhase += juce::MathConstants<double>::twoPi * baseHz
                                * ratios[(size_t) engineRatio[(size_t) i]] / sr;
            if (engine.motionPhase >= juce::MathConstants<double>::twoPi)
                engine.motionPhase -= juce::MathConstants<double>::twoPi;
        }
        const float brightness = colourSmooth.getNextValue()
                               * (1.0f + pressure * 1.8f + modWheel * .5f);
        const float currentResonance = resonanceSmooth.getNextValue();
        left = filter (colourFilter[0], left, brightness, currentResonance);
        right = filter (colourFilter[1], right, brightness * 1.004f, currentResonance);
        const auto wet = processSpace (left, right);
        const float wetMix = spaceSmooth.getNextValue();
        left = left * (1.0f - wetMix * .36f) + wet[0] * wetMix;
        right = right * (1.0f - wetMix * .36f) + wet[1] * wetMix;
        const float output = juce::Decibels::decibelsToGain (outputSmooth.getNextValue())
                           * silenceSmooth.getNextValue();
        const std::array<float, 2> preDc { left * output, right * output };
        for (int channel = 0; channel < channels; ++channel)
        {
            const float dc = preDc[(size_t) channel] - dcInput[(size_t) channel] + outputDcCoefficient() * dcOutput[(size_t) channel];
            dcInput[(size_t) channel] = preDc[(size_t) channel];
            dcOutput[(size_t) channel] = dc;
            const float rendered = protect (dc);
            buffer.setSample (channel, sample, rendered);
            masterMeter = juce::jmax (masterMeter, std::abs (rendered));
        }
        if (channels == 1)
            dcInput[1] = dcOutput[1] = 0;
        if (++scopeDivider >= 8)
        {
            scopeDivider = 0;
            const int write = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((write + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
            uiScope[(size_t) write].store (channels > 0 ? buffer.getSample (0, sample) : 0);
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        uiEngineEnergy[(size_t) i].store (juce::jlimit (0.0f, 1.0f, meter[(size_t) i] * 3.0f));
        uiOrbit[(size_t) i].store ((float) (engines[(size_t) i].motionPhase / juce::MathConstants<double>::twoPi));
    }
    uiFeedbackEnergy.store (juce::jlimit (0.0f, 1.0f, feedbackMeter));
    uiMasterEnergy.store (juce::jlimit (0.0f, 1.0f, masterMeter * 3.0f));
    uiOutputPeak.store (juce::jmax (masterMeter, uiOutputPeak.load (std::memory_order_relaxed) * .84f),
                        std::memory_order_relaxed);
    uiAnchorNote.store ((int) std::round (anchorCurrent));
}

void DroneMachineProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    pullParameters();
    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition())
            if (const auto bpm = position->getBpm())
                currentBpm = juce::jlimit (20.0, 400.0, *bpm);
    if (emergencySilence && ! feedbackCleared)
    {
        clearFeedback();
        feedbackCleared = true;
    }
    else if (! emergencySilence)
        feedbackCleared = false;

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
}

juce::AudioProcessorEditor* DroneMachineProcessor::createEditor()
{
    return new DroneMachineEditor (*this);
}
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DroneMachineProcessor();
}
#endif
