#include "AmpSim.h"
#include "AmpEditor.h"
#include "dsp/Dynamics.h"
#include "core/SampleIO.h"
#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    void AmpSimProcessor::PedalRuntime::prepare (double sampleRate)
    {
        rate = std::max (8000.0, sampleRate);
        const int delaySamples = (int) std::ceil (rate * 0.75) + 8;
        for (auto& channel : channels)
            channel.delay.assign ((size_t) delaySamples, 0.0f);
        reset();
    }

    void AmpSimProcessor::PedalRuntime::reset() noexcept
    {
        for (auto& channel : channels)
        {
            channel.writeIndex = 0;
            channel.validDelaySamples = 0;
            channel.envelope = channel.hpInput = channel.hpOutput = 0.0f;
            channel.toneState = channel.wahLow = channel.wahBand = 0.0f;
            channel.delayTone = channel.lfoPhase = 0.0f;
            channel.phaserState.fill (0.0f);
        }
    }

    void AmpSimProcessor::PedalRuntime::setType (int type) noexcept
    {
        if (type == currentType) return;
        reset(); // invalidate delay history without clearing a large buffer in the callback
        currentType = type;
    }

    float AmpSimProcessor::PedalRuntime::process (
        int channelIndex, int type, float input, float amount,
        float tone, float mix, float levelDb) noexcept
    {
        if (type <= 0)
            return input;

        auto& state = channels[(size_t) juce::jlimit (0, 1, channelIndex)];
        amount = juce::jlimit (0.0f, 1.0f, amount);
        tone = juce::jlimit (0.0f, 1.0f, tone);
        mix = juce::jlimit (0.0f, 1.0f, mix);
        const float sr = (float) rate;
        auto onePole = [&] (float sample, float cutoff)
        {
            const float coefficient = 1.0f - std::exp (
                -6.28318530718f * juce::jlimit (20.0f, sr * 0.42f, cutoff) / sr);
            state.toneState += (sample - state.toneState) * coefficient;
            return state.toneState;
        };
        auto highpass = [&] (float sample, float cutoff)
        {
            const float coefficient = std::exp (
                -6.28318530718f * juce::jlimit (12.0f, sr * 0.2f, cutoff) / sr);
            const float result = sample - state.hpInput + coefficient * state.hpOutput;
            state.hpInput = sample;
            state.hpOutput = result;
            return result;
        };
        auto readDelay = [&] (float delaySamples)
        {
            if (state.delay.empty()) return 0.0f;
            delaySamples = juce::jlimit (1.0f, (float) state.delay.size() - 2.0f, delaySamples);
            if (delaySamples + 1.0f > (float) state.validDelaySamples) return 0.0f;
            float position = (float) state.writeIndex - delaySamples;
            while (position < 0.0f) position += (float) state.delay.size();
            const int first = (int) position;
            const int second = (first + 1) % (int) state.delay.size();
            const float fraction = position - (float) first;
            return state.delay[(size_t) first]
                + (state.delay[(size_t) second] - state.delay[(size_t) first]) * fraction;
        };
        auto writeDelay = [&] (float sample)
        {
            if (state.delay.empty()) return;
            state.delay[(size_t) state.writeIndex] = sample;
            state.writeIndex = (state.writeIndex + 1) % (int) state.delay.size();
            state.validDelaySamples = std::min ((int) state.delay.size(), state.validDelaySamples + 1);
        };

        float wet = input;
        switch (type)
        {
            case 1: // Studio/FET-style compressor
            {
                const float detector = std::abs (input);
                const float attack = 1.0f - std::exp (-1.0f / (sr * 0.0025f));
                const float release = 1.0f - std::exp (
                    -1.0f / (sr * (0.055f + tone * 0.28f)));
                state.envelope += (detector - state.envelope)
                    * (detector > state.envelope ? attack : release);
                const float threshold = juce::Decibels::decibelsToGain (-10.0f - amount * 24.0f);
                const float ratio = 2.0f + amount * 10.0f;
                float gain = 1.0f;
                if (state.envelope > threshold)
                    gain = std::pow (threshold / state.envelope, 1.0f - 1.0f / ratio);
                wet = input * gain * (1.0f + amount * 0.42f);
                break;
            }
            case 2: // Clean/treble boost
            {
                const float tightened = highpass (input, 180.0f + tone * 1500.0f);
                wet = input + (tightened - input) * tone * 0.82f;
                wet *= 1.0f + amount * 3.2f;
                break;
            }
            case 3: // Mid-focused soft-diode overdrive
            {
                const float tightened = highpass (input, 380.0f + tone * 520.0f);
                const float gain = 1.0f + amount * 34.0f;
                const float bias = 0.06f + amount * 0.08f;
                const float clipped = std::tanh (tightened * gain + bias) - std::tanh (bias);
                wet = onePole (clipped, 1100.0f + tone * 6100.0f) * 0.92f;
                break;
            }
            case 4: // Hard-clipping distortion
            {
                const float tightened = highpass (input, 85.0f + tone * 240.0f);
                const float driven = tightened * (2.5f + amount * 48.0f);
                const float clipped = std::atan (driven) * 0.63661977f;
                wet = onePole (clipped, 900.0f + tone * 7600.0f);
                break;
            }
            case 5: // Biased transistor fuzz
            {
                const float tightened = highpass (input, 42.0f + tone * 120.0f);
                const float gain = 6.0f + amount * 76.0f;
                const float bias = 0.18f - tone * 0.11f;
                float driven = tightened * gain;
                driven += std::abs (driven) * (0.08f + amount * 0.12f);
                const float clipped = std::tanh (driven + bias) - std::tanh (bias);
                wet = onePole (clipped, 700.0f + tone * 5000.0f) * 0.86f;
                break;
            }
            case 6: // Resonant wah
            {
                const float frequency = 260.0f * std::pow (8.8f, amount);
                const float coefficient = 2.0f * std::sin (
                    juce::MathConstants<float>::pi * frequency / sr);
                const float damping = 0.18f + (1.0f - tone) * 0.52f;
                const float wahHigh = input - state.wahLow - damping * state.wahBand;
                state.wahBand += coefficient * wahHigh;
                state.wahLow += coefficient * state.wahBand;
                wet = state.wahBand * (1.25f - damping * 0.35f);
                break;
            }
            case 7: // Bucket-brigade-style chorus
            {
                const float rateHz = 0.12f + tone * 3.2f;
                state.lfoPhase += 6.28318530718f * rateHz / sr;
                if (state.lfoPhase >= 6.28318530718f) state.lfoPhase -= 6.28318530718f;
                const float delaySeconds = 0.012f
                    + std::sin (state.lfoPhase) * (0.0015f + amount * 0.0045f);
                wet = readDelay (delaySeconds * sr);
                writeDelay (input);
                break;
            }
            case 8: // Four-stage optical phaser
            {
                const float rateHz = 0.08f + tone * 2.4f;
                state.lfoPhase += 6.28318530718f * rateHz / sr;
                if (state.lfoPhase >= 6.28318530718f) state.lfoPhase -= 6.28318530718f;
                const float sweep = 0.5f + 0.5f * std::sin (state.lfoPhase);
                const float frequency = 180.0f + sweep * (500.0f + amount * 1800.0f);
                const float tangent = std::tan (
                    juce::MathConstants<float>::pi * frequency / sr);
                const float coefficient = (1.0f - tangent) / (1.0f + tangent);
                wet = input;
                for (auto& memory : state.phaserState)
                {
                    const float next = -coefficient * wet + memory;
                    memory = wet + coefficient * next;
                    wet = next;
                }
                break;
            }
            case 9: // Filtered analog-style delay
            {
                const float delayed = readDelay ((0.075f + amount * 0.62f) * sr);
                const float coefficient = 1.0f - std::exp (
                    -6.28318530718f * (1100.0f + tone * 4800.0f) / sr);
                state.delayTone += (delayed - state.delayTone) * coefficient;
                writeDelay (input + state.delayTone * (0.18f + tone * 0.56f));
                wet = state.delayTone;
                break;
            }
            default: break;
        }

        wet *= juce::Decibels::decibelsToGain (levelDb);
        return juce::jlimit (-8.0f, 8.0f, input + (wet - input) * mix);
    }

    APVTS::ParameterLayout AmpSimProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "channel", 1 }, "Channel",
                   StringArray { "Clean", "Vintage", "Modern", "Fuzz" }, 1));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gate", 1 }, "Gate",
                   NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -80.0f));          // threshold (-80 = off)
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive",
                   NormalisableRange<float> (0.0f, 40.0f, 0.1f), 16.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "boost", 1 }, "Boost",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "bias", 1 }, "Bias",
                   NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sag", 1 }, "Sag",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "master", 1 }, "Master Volume",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.72f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "power", 1 }, "Power Amp",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.45f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "bass", 1 }, "Bass",
                   NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "mid", 1 }, "Mid",
                   NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "treble", 1 }, "Treble",
                   NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "presence", 1 }, "Presence",
                   NormalisableRange<float> (-6.0f, 10.0f, 0.1f), 2.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Resonance",
                   NormalisableRange<float> (-6.0f, 10.0f, 0.1f), 2.0f));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "cabinet", 1 }, "Cabinet",
                   StringArray { "Off", "1x12", "2x12", "4x12" }, 3));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mic", 1 }, "Mic",
                   StringArray { "Close", "Edge", "Room" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "reverb", 1 }, "Reverb",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room Mic",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -6.0f));
        for (int slot = 1; slot <= pedalSlotCount; ++slot)
        {
            const auto prefix = "pedal" + String (slot);
            l.add (std::make_unique<AudioParameterChoice> (
                ParameterID { prefix + "type", 1 }, "Pedal " + String (slot) + " Type",
                StringArray { "Off", "Compressor", "Clean Boost", "Overdrive", "Distortion",
                              "Fuzz", "Wah", "Chorus", "Phaser", "Delay" }, 0));
            l.add (std::make_unique<AudioParameterChoice> (
                ParameterID { prefix + "where", 1 }, "Pedal " + String (slot) + " Position",
                StringArray { "Amp Front", "FX Loop" }, slot < 3 ? 0 : 1));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { prefix + "amount", 1 }, "Pedal " + String (slot) + " Amount",
                NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { prefix + "tone", 1 }, "Pedal " + String (slot) + " Tone",
                NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { prefix + "mix", 1 }, "Pedal " + String (slot) + " Mix",
                NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { prefix + "level", 1 }, "Pedal " + String (slot) + " Level",
                NormalisableRange<float> (-18.0f, 12.0f, 0.1f), 0.0f));
        }
        // Append IDs so existing host automation indices remain stable.
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "input", 1 }, "Input Trim",
                   NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "tight", 1 }, "Low Tightness",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "gatemode", 1 }, "Gate Mode",
                   StringArray { "Natural", "Tight Metal" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gatehold", 1 }, "Gate Hold",
                   NormalisableRange<float> (0.0f, 80.0f, 0.1f), 8.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gaterelease", 1 }, "Gate Release",
                   NormalisableRange<float> (5.0f, 250.0f, 0.1f), 28.0f));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "cabsource", 1 }, "Cabinet Source",
                   StringArray { "Modeled", "User IR" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "cablow", 1 }, "Cabinet Low Cut",
                   NormalisableRange<float> (20.0f, 200.0f, 0.1f), 20.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "cabhigh", 1 }, "Cabinet High Cut",
                   NormalisableRange<float> (2500.0f, 20000.0f, 1.0f, 0.4f), 20000.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "micblend", 1 }, "Second Mic Blend",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        for (int slot = 1; slot <= pedalSlotCount; ++slot)
            l.add (std::make_unique<AudioParameterBool> (ParameterID { "pedal" + String (slot) + "enabled", 1 },
                       "Pedal " + String (slot) + " Enabled", true));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "cabgain", 1 }, "Cabinet Level",
                   NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
        return l;
    }

    AmpSimProcessor::CabVoice AmpSimProcessor::voiceFor (int cab, int mic) noexcept
    {
        CabVoice v;
        switch (cab)
        {
            case 1:  v = {  80.0f, 5500.0f, 500.0f, -2.0f, 3000.0f, 3.0f }; break;   // 1x12 (American combo)
            case 2:  v = {  95.0f, 5000.0f, 450.0f, -3.0f, 2800.0f, 4.0f }; break;   // 2x12 (British combo)
            default: v = {  95.0f, 4500.0f, 480.0f, -4.0f, 2600.0f, 4.0f }; break;   // 4x12 (British stack)
        }
        if (mic == 1)      { v.lp *= 0.82f; v.presDb *= 0.6f; }                      // off-axis: softer top
        else if (mic == 2) { v.lp *= 0.90f; v.presDb *= 0.5f; v.hp *= 0.85f; }       // room: darker, fuller lows
        return v;
    }

    AmpSimProcessor::AmpSimProcessor()
        : PluginBase ("Dish Soap Amp", layout(), false)
    {
        channelParam  = apvts.getRawParameterValue ("channel");
        gateParam     = apvts.getRawParameterValue ("gate");
        driveParam    = apvts.getRawParameterValue ("drive");
        boostParam    = apvts.getRawParameterValue ("boost");
        biasParam     = apvts.getRawParameterValue ("bias");
        sagParam      = apvts.getRawParameterValue ("sag");
        masterParam   = apvts.getRawParameterValue ("master");
        powerParam    = apvts.getRawParameterValue ("power");
        bassParam     = apvts.getRawParameterValue ("bass");
        midParam      = apvts.getRawParameterValue ("mid");
        trebleParam   = apvts.getRawParameterValue ("treble");
        presenceParam = apvts.getRawParameterValue ("presence");
        resonParam    = apvts.getRawParameterValue ("resonance");
        cabParam      = apvts.getRawParameterValue ("cabinet");
        micParam      = apvts.getRawParameterValue ("mic");
        reverbParam   = apvts.getRawParameterValue ("reverb");
        roomParam     = apvts.getRawParameterValue ("room");
        levelParam    = apvts.getRawParameterValue ("level");
        inputParam = apvts.getRawParameterValue ("input");
        tightParam = apvts.getRawParameterValue ("tight");
        gateModeParam = apvts.getRawParameterValue ("gatemode");
        gateHoldParam = apvts.getRawParameterValue ("gatehold");
        gateReleaseParam = apvts.getRawParameterValue ("gaterelease");
        cabSourceParam = apvts.getRawParameterValue ("cabsource");
        cabLowParam = apvts.getRawParameterValue ("cablow");
        cabHighParam = apvts.getRawParameterValue ("cabhigh");
        micBlendParam = apvts.getRawParameterValue ("micblend");
        cabGainParam = apvts.getRawParameterValue ("cabgain");
        for (int slot = 0; slot < pedalSlotCount; ++slot)
        {
            const auto prefix = "pedal" + juce::String (slot + 1);
            pedalTypeParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "type");
            pedalWhereParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "where");
            pedalAmountParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "amount");
            pedalToneParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "tone");
            pedalMixParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "mix");
            pedalLevelParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "level");
            pedalEnabledParam[(size_t) slot] = apvts.getRawParameterValue (prefix + "enabled");
        }

        //          name              gate  drive bass mid  treb pres reson cab mic  rev   level
        auto p = [] (const char* n, float g, float dr, float b, float m, float t,
                     float pr, float rs, float cb, float mc, float rv, float lv,
                     float ch = 1, float boost = 0, float bias = 0,
                     float sag = 0, float room = 0,
                     float master = 0.72f, float power = 0.45f)
        {
            std::vector<std::pair<juce::String, float>> values {
                { "channel", ch },
                { "gate", g }, { "drive", dr }, { "bass", b }, { "mid", m }, { "treble", t },
                { "boost", boost }, { "bias", bias }, { "sag", sag },
                { "master", master }, { "power", power },
                { "presence", pr }, { "resonance", rs }, { "cabinet", cb }, { "mic", mc },
                { "reverb", rv }, { "room", room }, { "level", lv } };
            for (int slot = 1; slot <= AmpSimProcessor::pedalSlotCount; ++slot)
            {
                const auto prefix = "pedal" + juce::String (slot);
                values.emplace_back (prefix + "type", 0.0f);
                values.emplace_back (prefix + "where", slot < 3 ? 0.0f : 1.0f);
                values.emplace_back (prefix + "amount", 0.5f);
                values.emplace_back (prefix + "tone", 0.5f);
                values.emplace_back (prefix + "mix", 1.0f);
                values.emplace_back (prefix + "level", 0.0f);
            }
            return PluginBase::FactoryPreset { n, std::move (values) };
        };
        factoryPresets = {
            p ("Clean Combo",    -80, 5,  1,  1,  1.5f, 2, 2, 1, 0, 0.20f,  6.0f, 0, 0, -0.08f, 0.12f, 0.10f),
            p ("Sparkle Clean",  -80, 8,  0, -1,  3,    4, 1, 1, 0, 0.25f, 4.1f, 0, 0, -0.04f, 0.08f, 0.12f),
            p ("Blues Breakup",  -70, 16, 1,  3,  1,    2, 2, 2, 0, 0.15f, -10.0f, 1, 0.08f, 0.10f, 0.28f, 0.08f),
            p ("Classic Crunch", -60, 22, 2,  2,  2,    3, 3, 3, 0, 0.10f, -13.8f, 1, 0.18f, 0.08f, 0.32f, 0.06f),
            p ("Rhythm Drive",   -55, 27, 3,  1,  1,    2, 4, 3, 1, 0.00f, -16.0f, 2, 0.42f, 0.04f, 0.26f, 0.03f),
            p ("Lead Boost",     -55, 30, 1,  4,  2,    4, 3, 3, 0, 0.20f, -14.5f, 1, 0.30f, 0.14f, 0.38f, 0.10f),
            p ("Modern Metal",   -45, 36, 5, -4,  4,    5, 5, 3, 0, 0.00f, -20.8f, 2, 0.78f, 0.06f, 0.34f, 0.02f),
            p ("Fuzz Wall",      -50, 40, 3,  2,  0,    1, 3, 3, 2, 0.15f, -16.3f, 3, 0.12f, 0.38f, 0.46f, 0.14f),
            p ("Direct (no cab)",-80, 10, 0,  0,  0,    1, 0, 0, 0, 0.00f, -8.0f),
            p ("Jazz Clean",     -80, 7,  2,  0,  1,    1, 3, 1, 1, 0.15f, 5.1f, 0, 0, -0.12f, 0.18f, 0.12f),
            p ("Edge of Break",  -70, 19, 2,  2,  2,    3, 2, 2, 1, 0.12f, -9.9f, 1, 0.12f, 0.08f, 0.30f, 0.08f),
            p ("Bass Amp",       -70, 12, 4,  1, -1,    0, 5, 2, 0, 0.00f, 1.2f, 0, 0, 0.02f, 0.42f, 0.06f),
            p ("Doom Fuzz",      -50, 38, 5,  0, -1,    1, 5, 3, 2, 0.10f, -16.4f, 3, 0.05f, 0.48f, 0.58f, 0.18f),
            p ("Clean: Studio Room", -78, 7, 1, 0, 2, 3, 2, 1, 1, 0.12f, 4.5f, 0, 0, -0.06f, 0.14f, 0.30f),
            p ("Crunch: British 2x12", -62, 23, 2, 2, 2, 3, 3, 2, 0, 0.08f, -13.1f, 1, 0.22f, 0.10f, 0.36f, 0.06f),
            p ("Crunch: American Edge", -68, 18, 1, 3, 2, 3, 2, 1, 1, 0.10f, -10.6f, 1, 0.12f, 0.05f, 0.26f, 0.10f),
            p ("Lead: Singing Vintage", -58, 29, 1, 5, 2, 4, 3, 3, 0, 0.22f, -13.6f, 1, 0.30f, 0.16f, 0.48f, 0.12f),
            p ("Lead: Modern Cut", -52, 32, 1, 2, 4, 6, 3, 3, 0, 0.16f, -18.5f, 2, 0.55f, 0.05f, 0.34f, 0.06f),
            p ("Metal: Tight Rhythm", -44, 34, 2, -3, 3, 5, 4, 3, 0, 0.00f, -21.5f, 2, 0.90f, 0.03f, 0.24f, 0.02f),
            p ("Bass: Modern Grind", -62, 18, 5, 1, 0, 1, 6, 2, 1, 0.00f, -13.2f, 2, 0.18f, 0.08f, 0.44f, 0.08f),
        };

        auto setValue = [] (FactoryPreset& preset, const juce::String& id, float value)
        {
            for (auto& stored : preset.values)
                if (stored.first == id)
                {
                    stored.second = value;
                    return;
                }
            preset.values.emplace_back (id, value);
        };
        auto setPedal = [&setValue] (FactoryPreset& preset, int slot, int type, int where,
                                     float amount, float tone, float mix, float level)
        {
            const auto prefix = "pedal" + juce::String (juce::jlimit (1, pedalSlotCount, slot));
            setValue (preset, prefix + "type", (float) type);
            setValue (preset, prefix + "where", (float) where);
            setValue (preset, prefix + "amount", amount);
            setValue (preset, prefix + "tone", tone);
            setValue (preset, prefix + "mix", mix);
            setValue (preset, prefix + "level", level);
        };
        auto addRig = [&] (FactoryPreset preset,
                           std::initializer_list<std::array<float, 7>> pedalSettings)
        {
            for (const auto& pedal : pedalSettings)
                setPedal (preset, (int) pedal[0], (int) pedal[1], (int) pedal[2],
                          pedal[3], pedal[4], pedal[5], pedal[6]);
            factoryPresets.push_back (std::move (preset));
        };

        // Existing program indices stay stable. The two established metal programs now include
        // the same kind of front-end mid boost commonly used to tighten a physical high-gain head.
        setPedal (factoryPresets[6], 1, 3, 0, 0.18f, 0.72f, 1.0f, 1.5f);
        setPedal (factoryPresets[18], 1, 3, 0, 0.10f, 0.78f, 1.0f, 2.0f);

        addRig (p ("Rig: Compressed Clean", -76, 5, 1, 0, 2, 3, 2, 1, 0, 0.16f, 6.0f,
                   0, 0, -0.05f, 0.10f, 0.12f, 0.82f, 0.30f),
                { { 1, 1, 0, 0.44f, 0.62f, 0.78f, 2.5f } });
        addRig (p ("Rig: Edge Boost", -68, 16, 1, 2, 2, 3, 2, 2, 0, 0.08f, -13.0f,
                   1, 0.10f, 0.06f, 0.22f, 0.06f, 0.70f, 0.50f),
                { { 1, 2, 0, 0.38f, 0.72f, 1.0f, 1.5f } });
        addRig (p ("Rig: Blues Drive", -66, 18, 1, 3, 1, 2, 2, 2, 1, 0.10f, -15.0f,
                   1, 0.10f, 0.10f, 0.32f, 0.08f, 0.72f, 0.58f),
                { { 1, 3, 0, 0.30f, 0.48f, 0.88f, -1.0f } });
        addRig (p ("Rig: Classic Stack", -58, 22, 2, 2, 2, 3, 3, 3, 0, 0.08f, -15.9f,
                   1, 0.18f, 0.08f, 0.32f, 0.05f, 0.78f, 0.66f),
                { { 1, 2, 0, 0.22f, 0.58f, 1.0f, 1.0f },
                  { 3, 8, 1, 0.34f, 0.24f, 0.28f, 0.0f } });
        addRig (p ("Rig: Modern Chug", -43, 33, 1, -3, 4, 5, 5, 3, 0, 0.0f, -22.6f,
                   2, 0.62f, 0.03f, 0.18f, 0.01f, 0.82f, 0.74f),
                { { 1, 3, 0, 0.08f, 0.82f, 1.0f, 2.5f } });
        addRig (p ("Rig: Precision Metal", -41, 31, 0, -4, 4, 6, 4, 3, 0, 0.0f, -22.7f,
                   2, 0.52f, 0.02f, 0.14f, 0.01f, 0.84f, 0.68f),
                { { 1, 1, 0, 0.20f, 0.34f, 0.42f, 0.0f },
                  { 2, 3, 0, 0.05f, 0.88f, 1.0f, 3.0f } });
        addRig (p ("Rig: Doom Floor", -54, 29, 5, 0, -2, 1, 6, 3, 2, 0.05f, -20.1f,
                   3, 0.04f, 0.34f, 0.54f, 0.10f, 0.86f, 0.88f),
                { { 1, 5, 0, 0.82f, 0.34f, 1.0f, -3.0f } });
        addRig (p ("Rig: Wah Lead", -56, 27, 0, 4, 3, 5, 3, 3, 0, 0.14f, -15.9f,
                   1, 0.30f, 0.12f, 0.36f, 0.05f, 0.80f, 0.62f),
                { { 1, 6, 0, 0.64f, 0.58f, 0.82f, 0.0f },
                  { 3, 9, 1, 0.28f, 0.32f, 0.18f, -2.0f } });
        addRig (p ("Rig: Chorus Clean", -78, 6, 0, -1, 3, 4, 1, 1, 1, 0.10f, 6.0f,
                   0, 0, -0.04f, 0.08f, 0.12f, 0.82f, 0.28f),
                { { 3, 7, 1, 0.58f, 0.22f, 0.42f, 3.0f } });
        addRig (p ("Rig: Phaser Crunch", -64, 21, 2, 2, 2, 3, 3, 2, 1, 0.06f, -11.1f,
                   1, 0.15f, 0.08f, 0.30f, 0.05f, 0.76f, 0.58f),
                { { 3, 8, 1, 0.70f, 0.30f, 0.48f, 0.0f } });
        addRig (p ("Rig: Ambient Echo", -74, 7, 1, 0, 2, 3, 2, 2, 2, 0.22f, 6.0f,
                   0, 0, -0.08f, 0.12f, 0.18f, 0.90f, 0.32f),
                { { 3, 7, 1, 0.42f, 0.16f, 0.34f, 1.5f },
                  { 4, 9, 1, 0.52f, 0.46f, 0.30f, 3.0f } });
        addRig (p ("Rig: Bass Grind", -64, 15, 5, 1, 0, 1, 6, 2, 1, 0.0f, -16.5f,
                   2, 0.12f, 0.04f, 0.30f, 0.04f, 0.76f, 0.58f),
                { { 1, 1, 0, 0.28f, 0.70f, 0.62f, 0.0f },
                  { 2, 4, 0, 0.24f, 0.34f, 0.34f, -3.0f } });

        // Complete rigs with less preamp saturation, defined upper mids and
        // controlled low end. The original 32 program indices remain intact.
        struct MetalRig { const char* name; float drive, bass, mid, treble, tight, gate, release, highcut, blend, level; };
        const MetalRig metalRigs[] {
            { "Metal: Iron Rhythm",       29,  2,  1, 3, .48f, -48, 24, 8500, .22f, -20.7f },
            { "Metal: Drop C Precision",  31,  1,  2, 3, .62f, -46, 18, 7800, .32f, -20.7f },
            { "Metal: Seven String",      30,  3,  1, 2, .52f, -49, 28, 7200, .38f, -20.4f },
            { "Metal: Baritone Grind",    28,  3,  3, 2, .42f, -51, 32, 6800, .44f, -20.2f },
            { "Metal: Thrash Bite",       27,  1, -1, 4, .36f, -49, 26, 9200, .12f, -20.6f },
            { "Metal: Progressive Cut",  28,  0,  4, 2, .58f, -47, 20, 8200, .30f, -20.5f },
            { "Metal: Blackened Edge",    32,  1, -2, 5, .40f, -52, 38, 9800, .08f, -21.0f },
            { "Metal: Death Mid Punch",   30,  2,  5, 1, .55f, -47, 22, 7000, .40f, -20.4f },
            { "Metal: Dry Djent",         27,  0,  3, 3, .72f, -44, 12, 8000, .26f, -20.5f },
            { "Metal: Open Chord Wall",   25,  2,  2, 2, .24f, -56, 75, 7600, .46f, -19.8f },
            { "Metal: Fluid Lead",        31,  1,  5, 2, .28f, -57, 95, 7000, .36f, -20.1f },
            { "Metal: Sludge Weight",     33,  5,  1, 0, .08f, -58, 120, 5800, .62f, -19.1f }
        };
        for (int index = 0; index < (int) std::size (metalRigs); ++index)
        {
            const auto& rig = metalRigs[index];
            auto preset = p (rig.name, rig.gate, rig.drive, rig.bass, rig.mid, rig.treble,
                3, 3, 3, 0, 0, rig.level, 2, .08f, .025f, index == 11 ? .4f : .12f,
                .025f, .76f, index == 11 ? .74f : .42f);
            setValue (preset, "gatemode", 1);
            setValue (preset, "gatehold", index == 8 ? 3.0f : 8.0f);
            setValue (preset, "gaterelease", rig.release);
            setValue (preset, "tight", rig.tight);
            setValue (preset, "cablow", index == 2 || index == 3 ? 45.0f : 60.0f);
            setValue (preset, "cabhigh", rig.highcut);
            setValue (preset, "micblend", rig.blend);
            setPedal (preset, 1, 3, 0, .045f, .56f, .85f, 3.0f);
            if (index == 10)
                setPedal (preset, 3, 9, 1, .36f, .38f, .16f, 0.0f);
            if (index == 11)
                setPedal (preset, 1, 5, 0, .42f, .30f, .48f, -3.0f);
            factoryPresets.push_back (std::move (preset));
        }
        addRig (p ("Studio: Pedal Platform", -80, 4, 1, 1, 1, 1, 1, 2, 1, .08f, 6.0f,
                   0, 0, -.04f, .08f, .06f, .85f, .22f), {});
        addRig (p ("Studio: Glass Chorus", -76, 7, 0, 1, 2, 2, 1, 1, 1, .10f, 6.0f,
                   0, 0, 0, .10f, .08f, .85f, .30f), { { 3, 7, 1, .40f, .20f, .30f, 0 } });
        addRig (p ("Studio: Dynamic Crunch", -65, 21, 1, 3, 2, 2, 2, 2, 1, .06f, -11.9f,
                   1, .12f, .08f, .22f, .06f, .72f, .42f), { { 1, 2, 0, .12f, .42f, .75f, 0 } });
        addRig (p ("Studio: Bass Pick Attack", -65, 17, 4, 3, 1, 1, 4, 2, 1, 0, -14.2f,
                   2, .08f, .02f, .22f, .04f, .76f, .40f), { { 1, 1, 0, .3f, .6f, .5f, 0 } });
        // Boutique rigs spanning sparkling clean to razor-tight modern metal,
        // plus a pedal-fuzz rig voiced to pair with Dish Soap Circuit.
        // Indices 0..47 remain untouched for backwards compatibility.
        addRig (p ("Boutique: Twin Glass", -80, 5, 1.5f, -1.0f, 2.5f, 3.5f, 1.5f, 1, 0, 0.22f, 5.5f,
                   0, 0.0f, -0.06f, 0.14f, 0.10f, 0.84f, 0.28f),
                { { 1, 1, 0, 0.28f, 0.55f, 0.65f, 1.5f } });
        setValue (factoryPresets.back(), "micblend", 0.25f);
        setValue (factoryPresets.back(), "cabgain", 2.2f);

        addRig (p ("Boutique: Tweed Edge", -72, 17, 1.0f, 2.0f, 1.5f, 2.5f, 2.0f, 1, 1, 0.14f, -11.1f,
                   1, 0.06f, 0.10f, 0.42f, 0.12f, 0.78f, 0.68f), {});
        setValue (factoryPresets.back(), "micblend", 0.20f);

        addRig (p ("Boutique: Plexi Roar", -64, 22, 1.5f, 2.5f, 2.0f, 3.5f, 2.5f, 3, 0, 0.10f, -15.3f,
                   1, 0.14f, 0.08f, 0.34f, 0.08f, 0.84f, 0.72f), {});
        setValue (factoryPresets.back(), "micblend", 0.35f);

        addRig (p ("Boutique: JCM800 Crunch", -58, 24, 1.5f, 3.0f, 2.5f, 3.5f, 3.0f, 3, 0, 0.08f, -18.7f,
                   1, 0.20f, 0.08f, 0.26f, 0.06f, 0.78f, 0.60f),
                { { 1, 3, 0, 0.16f, 0.68f, 0.90f, 2.0f } });
        setValue (factoryPresets.back(), "micblend", 0.22f);

        addRig (p ("Boutique: 5150 Tight Metal", -46, 30, 1.5f, -1.0f, 3.5f, 4.5f, 3.5f, 3, 0, 0.0f, -21.4f,
                   2, 0.32f, 0.04f, 0.14f, 0.03f, 0.78f, 0.48f),
                { { 1, 3, 0, 0.06f, 0.72f, 0.92f, 2.5f } });
        setValue (factoryPresets.back(), "gatemode", 1.0f);
        setValue (factoryPresets.back(), "gatehold", 6.0f);
        setValue (factoryPresets.back(), "gaterelease", 20.0f);
        setValue (factoryPresets.back(), "tight", 0.55f);
        setValue (factoryPresets.back(), "cablow", 60.0f);
        setValue (factoryPresets.back(), "cabhigh", 8400.0f);
        setValue (factoryPresets.back(), "micblend", 0.28f);

        addRig (p ("Boutique: Recto Wall", -48, 31, 3.5f, -2.5f, 3.0f, 4.5f, 5.0f, 3, 0, 0.0f, -20.4f,
                   2, 0.28f, 0.06f, 0.24f, 0.04f, 0.80f, 0.56f),
                { { 1, 3, 0, 0.08f, 0.66f, 0.88f, 2.2f } });
        setValue (factoryPresets.back(), "gatemode", 1.0f);
        setValue (factoryPresets.back(), "gatehold", 8.0f);
        setValue (factoryPresets.back(), "gaterelease", 28.0f);
        setValue (factoryPresets.back(), "tight", 0.38f);
        setValue (factoryPresets.back(), "cablow", 50.0f);
        setValue (factoryPresets.back(), "cabhigh", 7800.0f);
        setValue (factoryPresets.back(), "micblend", 0.45f);

        addRig (p ("Boutique: Djent Razor", -43, 28, 0.5f, 3.5f, 3.5f, 5.5f, 3.0f, 3, 0, 0.0f, -22.6f,
                   2, 0.48f, 0.02f, 0.10f, 0.01f, 0.80f, 0.44f),
                { { 1, 1, 0, 0.24f, 0.36f, 0.45f, 0.5f },
                  { 2, 3, 0, 0.05f, 0.84f, 1.0f, 3.0f } });
        setValue (factoryPresets.back(), "gatemode", 1.0f);
        setValue (factoryPresets.back(), "gatehold", 3.0f);
        setValue (factoryPresets.back(), "gaterelease", 11.0f);
        setValue (factoryPresets.back(), "tight", 0.76f);
        setValue (factoryPresets.back(), "cablow", 75.0f);
        setValue (factoryPresets.back(), "cabhigh", 7600.0f);
        setValue (factoryPresets.back(), "micblend", 0.20f);

        addRig (p ("Rig: Bent Toy Fuzz", -62, 26, 2.5f, 1.5f, 1.0f, 2.0f, 3.0f, 2, 1, 0.24f, -14.6f,
                   3, 0.08f, 0.32f, 0.42f, 0.14f, 0.76f, 0.62f),
                { { 1, 5, 0, 0.68f, 0.44f, 0.85f, -2.5f },
                  { 3, 7, 1, 0.48f, 0.30f, 0.32f, 0.0f },
                  { 4, 9, 1, 0.42f, 0.44f, 0.28f, -1.0f } });
        setValue (factoryPresets.back(), "micblend", 0.35f);

        jassert (factoryPresets.size() == 56);
        // Cabinet makeup balances clean/ambient rigs without changing their
        // saturation, or changing the range/automation of the legacy Level ID.
        setValue (factoryPresets[0],  "cabgain", 0.8f);
        setValue (factoryPresets[9],  "cabgain", 2.4f);
        setValue (factoryPresets[13], "cabgain", 2.6f);
        setValue (factoryPresets[20], "cabgain", 0.5f);
        setValue (factoryPresets[28], "cabgain", 4.6f);
        setValue (factoryPresets[30], "cabgain", 5.4f);
        setValue (factoryPresets[44], "cabgain", 5.9f);
        setValue (factoryPresets[45], "cabgain", 3.9f);
    }

    double AmpSimProcessor::getTailLengthSeconds() const
    {
        // Serial delays accumulate tails. Bound each stage to -100 dB rather
        // than reporting the old fixed three seconds or padding every dry rig.
        double tail = 4.0; // cabinet (up to 1 s) plus the fixed reverb tank
        for (size_t slot = 0; slot < pedalSlotCount; ++slot)
            if (pedalTypeParam[slot]->load() > 8.5f && pedalEnabledParam[slot]->load() > .5f
                && pedalMixParam[slot]->load() > .001f)
            {
                const double delay = .075 + pedalAmountParam[slot]->load() * .62;
                const double feedback = .18 + pedalToneParam[slot]->load() * .56;
                tail += delay * std::log (1.0e-5) / std::log (feedback);
            }
        return tail;
    }

    void AmpSimProcessor::swapPedals (int first, int second)
    {
        if (first < 0 || first >= pedalSlotCount || second < 0 || second >= pedalSlotCount
            || first == second)
            return;
        static constexpr const char* suffixes[] {
            "type", "where", "amount", "tone", "mix", "level", "enabled"
        };
        for (const auto* suffix : suffixes)
        {
            auto* a = apvts.getParameter ("pedal" + juce::String (first + 1) + suffix);
            auto* b = apvts.getParameter ("pedal" + juce::String (second + 1) + suffix);
            if (a == nullptr || b == nullptr) continue;
            const float aValue = a->getValue(), bValue = b->getValue();
            a->beginChangeGesture(); b->beginChangeGesture();
            a->setValueNotifyingHost (bValue);
            b->setValueNotifyingHost (aValue);
            a->endChangeGesture(); b->endChangeGesture();
        }
    }

    juce::Result AmpSimProcessor::installCabinetIR (
        juce::AudioBuffer<float> audio, double rate, juce::String name)
    {
        if (! std::isfinite (rate) || rate < 8000.0 || rate > 192000.0
            || audio.getNumChannels() < 1 || audio.getNumChannels() > 2
            || audio.getNumSamples() < 2 || audio.getNumSamples() > rate)
            return juce::Result::fail ("Use a mono or stereo cabinet IR up to one second, at 8-192 kHz.");
        double energy = 0.0, maxSum = 0.0;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        {
            double sum = 0.0;
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const float value = audio.getSample (channel, sample);
                if (! std::isfinite (value)) return juce::Result::fail ("The IR contains invalid audio samples.");
                energy += (double) value * value;
                sum += std::abs (value);
            }
            maxSum = std::max (sum, maxSum);
        }
        if (energy < 1.0e-12) return juce::Result::fail ("The IR is silent.");
        if (maxSum > 8.0) return juce::Result::fail ("The stored IR exceeds the cabinet gain limit.");
        juce::AudioBuffer<float> queued (audio);
        if (! irMailbox.submit (std::move (queued), rate))
            return juce::Result::fail ("The cabinet is loading. Try again after playback processes a block.");
        savedIR = std::move (audio);
        irRate = rate;
        irName = std::move (name);
        return juce::Result::ok();
    }

    juce::Result AmpSimProcessor::loadCabinetIR (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr) return juce::Result::fail ("Cannot read this cabinet IR audio file.");
        if (! std::isfinite (reader->sampleRate) || reader->sampleRate < 8000.0 || reader->sampleRate > 192000.0
            || reader->numChannels < 1 || reader->numChannels > 2
            || reader->lengthInSamples < 2 || (double) reader->lengthInSamples > reader->sampleRate)
            return juce::Result::fail ("Use a mono or stereo cabinet IR up to one second, at 8-192 kHz.");
        juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
        if (! reader->read (&audio, 0, audio.getNumSamples(), 0, true, true))
            return juce::Result::fail ("Could not decode the complete cabinet IR.");
        double energy = 0.0, maxSum = 0.0;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        {
            double sum = 0.0;
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                const float value = audio.getSample (channel, sample);
                if (! std::isfinite (value)) return juce::Result::fail ("The IR contains invalid audio samples.");
                energy += (double) value * value;
                sum += std::abs (value);
            }
            maxSum = std::max (sum, maxSum);
        }
        if (energy < 1.0e-12) return juce::Result::fail ("The IR is silent.");
        audio.applyGain ((float) std::min (0.75 / std::sqrt (energy / audio.getNumChannels()), 4.0 / maxSum));
        const auto result = installCabinetIR (std::move (audio), reader->sampleRate, file.getFileNameWithoutExtension());
        if (result.wasOk())
            apvts.getParameter ("cabsource")->setValueNotifyingHost (1.0f);
        return result;
    }

    void AmpSimProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        auto xml = createParameterStateXml();
        if (xml == nullptr) return;
        if (savedIR.getNumSamples() > 0)
        {
            auto* ir = xml->createNewChildElement ("CabinetIR");
            ir->setAttribute ("name", irName);
            ir->addTextElement (encodeAudioBase64 (savedIR, irRate));
        }
        copyXmlToBinary (*xml, destination);
    }

    void AmpSimProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! isValidParameterStateXml (*xml)) return;
        if (auto* ir = xml->getChildByName ("CabinetIR"))
        {
            const auto encoded = ir->getAllSubText();
            if (encoded.length() > 2200000) return;
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            auto decoded = decodeAudioBase64 (formats, encoded, 1.0, 2, 192000.0);
            if (decoded.buffer == nullptr
                || installCabinetIR (*decoded.buffer, decoded.sampleRate, ir->getStringAttribute ("name", "Cabinet IR")).failed())
                return;
            xml->removeChildElement (ir, true);
        }
        else
        {
            // A legacy or modeled preset must not inherit the previous IR.
            if (savedIR.getNumSamples() > 0)
            {
                juce::AudioBuffer<float> identity (1, 1);
                identity.setSample (0, 0, 1.0f);
                if (! irMailbox.submit (std::move (identity), 48000.0)) return;
            }
            savedIR.setSize (0, 0);
            irName.clear();
        }
        restoreParameterStateXml (*xml);
    }

    float AmpSimProcessor::triodeShape (float x, float drive, float biasOffset, float asym) noexcept
    {
        auto curve = [asym] (float u) noexcept
        {
            // Positive half softens earlier into grid conduction; negative half swings firmer toward cutoff.
            const float k = u >= 0.0f
                ? (1.0f + asym * 0.85f)
                : std::max (0.35f, 1.0f - asym * 0.35f);
            return std::tanh (u * k) / k;
        };
        return curve (x * drive + biasOffset) - curve (biasOffset);
    }

    void AmpSimProcessor::makeCabinetKernel (int cabinet, int mic, double sampleRate,
                                             std::array<float, cabinetKernelSize>& kernel) noexcept
    {
        kernel.fill (0.0f);
        cabinet = juce::jlimit (0, 2, cabinet);
        mic = juce::jlimit (0, 2, mic);
        const float sr = (float) std::max (8000.0, sampleRate);
        const float maxHz = sr * 0.44f;
        const auto addTap = [&kernel, sr] (double timeMs, float gain) noexcept
        {
            const int idx = juce::jlimit (0, cabinetKernelSize - 1,
                                          (int) std::lround (sr * timeMs * 0.001));
            kernel[(size_t) idx] += gain;
        };

        // Direct cone arrival + baffle/multi-speaker/enclosure early reflections.
        kernel[0] = mic == 0 ? 1.0f : (mic == 1 ? 0.90f : 0.78f);
        addTap (0.38 + cabinet * 0.14, 0.14f + (float) cabinet * 0.025f);
        if (cabinet >= 1)
            addTap (0.78 + cabinet * 0.22, -0.09f - (float) cabinet * 0.02f);
        const float backWallGain = cabinet == 0 ? 0.08f : (cabinet == 1 ? -0.07f : -0.06f);
        addTap (1.45 + cabinet * 0.35 + mic * 0.30, backWallGain);
        if (mic == 2)
        {
            addTap (2.6,  0.07f);
            addTap (4.1, -0.055f);
            addTap (5.8,  0.04f);
        }

        // Subtle deterministic enclosure diffusion tail.
        const float decay = 0.0018f + (float) cabinet * 0.0005f + (mic == 2 ? 0.0012f : 0.0f);
        std::uint32_t random = 0x43414231u + (std::uint32_t) (cabinet * 37 + mic * 101);
        for (int sample = 1; sample < cabinetKernelSize; ++sample)
        {
            const float t = (float) sample / sr;
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = (float) (random & 0xffffu) / 32767.5f - 1.0f;
            kernel[(size_t) sample] += noise * 0.005f * std::exp (-t / decay);
        }

        // Voiced speaker + cone-breakup notch + box + mic biquad cascade.
        dsp::Biquad excursion, body, presence, notch1, notch2, coneLp, micLow, micHigh;
        if (cabinet == 0) // 1x12 American open-back Jensen
        {
            excursion.makePeak (sr, std::min (102.0f, maxHz), 1.45f, 3.0f);
            body.makePeak      (sr, std::min (380.0f, maxHz), 1.20f, -2.2f);
            presence.makePeak  (sr, std::min (2850.0f, maxHz), 1.50f, 2.4f);
            notch1.makePeak    (sr, std::min (4350.0f, maxHz), 3.60f, -5.5f);
            notch2.makePeak    (sr, std::min (5950.0f, maxHz), 4.20f, -4.5f);
            coneLp.makeLowpass (sr, std::min (5800.0f, maxHz), 0.80f);
        }
        else if (cabinet == 1) // 2x12 British Alnico/Greenback
        {
            excursion.makePeak (sr, std::min (95.0f, maxHz), 1.50f, 3.2f);
            body.makePeak      (sr, std::min (690.0f, maxHz), 1.30f, 1.8f);
            presence.makePeak  (sr, std::min (2350.0f, maxHz), 1.60f, 3.0f);
            notch1.makePeak    (sr, std::min (3850.0f, maxHz), 3.60f, -6.0f);
            notch2.makePeak    (sr, std::min (5350.0f, maxHz), 4.20f, -5.0f);
            coneLp.makeLowpass (sr, std::min (5300.0f, maxHz), 0.85f);
        }
        else // 4x12 closed-back Celestion V30
        {
            excursion.makePeak (sr, std::min (88.0f, maxHz), 1.65f, 3.6f);
            body.makePeak      (sr, std::min (355.0f, maxHz), 1.35f, -3.0f);
            presence.makePeak  (sr, std::min (2720.0f, maxHz), 1.65f, 3.6f);
            notch1.makePeak    (sr, std::min (4120.0f, maxHz), 3.80f, -6.8f);
            notch2.makePeak    (sr, std::min (5680.0f, maxHz), 4.40f, -5.2f);
            coneLp.makeLowpass (sr, std::min (5050.0f, maxHz), 0.88f);
        }

        if (mic == 0) // Close SM57
        {
            micLow.makePeak  (sr, std::min (160.0f, maxHz), 1.10f, 1.4f);
            micHigh.makePeak (sr, std::min (3350.0f, maxHz), 1.60f, 1.8f);
        }
        else if (mic == 1) // Edge Ribbon R121
        {
            micLow.makePeak       (sr, std::min (135.0f, maxHz), 1.00f, 2.2f);
            micHigh.makeHighShelf (sr, std::min (2700.0f, maxHz), -3.2f);
        }
        else // Room Condenser
        {
            micLow.makePeak       (sr, std::min (220.0f, maxHz), 1.10f, -1.2f);
            micHigh.makeHighShelf (sr, std::min (4200.0f, maxHz), 1.0f);
        }

        for (int sample = 0; sample < cabinetKernelSize; ++sample)
        {
            float v = kernel[(size_t) sample];
            v = excursion.process (v);
            v = body.process (v);
            v = presence.process (v);
            v = notch1.process (v);
            v = notch2.process (v);
            v = coneLp.process (v);
            v = micLow.process (v);
            v = micHigh.process (v);
            kernel[(size_t) sample] = v;
        }

        // 32-sample raised-cosine fade-out guarantees a clean tail decay to zero.
        constexpr int fadeSamples = 32;
        for (int k = 0; k < fadeSamples; ++k)
        {
            const float w = 0.5f * (1.0f + std::cos (
                juce::MathConstants<float>::pi * (float) (k + 1) / (float) fadeSamples));
            kernel[(size_t) (cabinetKernelSize - fadeSamples + k)] *= w;
        }

        double midMagSum = 0.0;
        static constexpr double refHz[] { 250.0, 500.0, 1000.0, 1800.0 };
        for (const double hz : refHz)
        {
            const double w = 2.0 * juce::MathConstants<double>::pi * hz / (double) sr;
            double re = 0.0, im = 0.0;
            for (int n = 0; n < cabinetKernelSize; ++n)
            {
                re += (double) kernel[(size_t) n] * std::cos (w * n);
                im -= (double) kernel[(size_t) n] * std::sin (w * n);
            }
            midMagSum += std::hypot (re, im);
        }
        const float midGain = (float) (midMagSum * 0.25);
        const float normalise = 0.88f / std::max (midGain, 1.0e-5f);
        for (auto& tap : kernel) tap *= normalise;
    }

    void AmpSimProcessor::buildCabinetKernels()
    {
        for (int cabinet = 0; cabinet < 3; ++cabinet)
            for (int mic = 0; mic < 3; ++mic)
                makeCabinetKernel (cabinet, mic, baseSr,
                                   cabinetKernels[(size_t) (cabinet * 3 + mic)]);
    }

    float AmpSimProcessor::processCabinetKernel (
        int channel, float input, int cabinet, int mic) noexcept
    {
        if (cabinet <= 0)
            return input;
        channel = juce::jlimit (0, 1, channel);
        cabinet = juce::jlimit (1, 3, cabinet);
        mic = juce::jlimit (0, 2, mic);
        auto& history = cabinetHistory[(size_t) channel];
        auto& write = cabinetWrite[(size_t) channel];
        const auto& kernel = cabinetKernels[(size_t) ((cabinet - 1) * 3 + mic)];
        const auto& second = cabinetKernels[(size_t) ((cabinet - 1) * 3 + (mic + 1) % 3)];
        const float blend = micBlend.getCurrentValue();
        history[(size_t) write] = input;
        float output = 0.0f;
        int read = write;
        for (int tap = 0; tap < cabinetKernelSize; ++tap)
        {
            output += history[(size_t) read] * (kernel[(size_t) tap]
                + (second[(size_t) tap] - kernel[(size_t) tap]) * blend);
            if (--read < 0) read = cabinetKernelSize - 1;
        }
        write = (write + 1) % cabinetKernelSize;
        return output;
    }

    void AmpSimProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        baseSr = sampleRate;
        preparedBlock = juce::jmax (1, maxBlock);
        const auto numCh = (size_t) juce::jmax (1, getTotalNumInputChannels());
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            numCh, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple);   // 4×
        oversampler->initProcessing ((size_t) juce::jmax (1, maxBlock));
        oversampler->reset();
        setLatencySamples ((int) std::round (oversampler->getLatencyInSamples()));
        // Bypassed, the dry signal is delayed by the same amount, so switching
        // the amp out does not move the track against the others.
        prepareLatencyMatchedBypass (sampleRate, preparedBlock);
        osSr = sampleRate * (double) oversampler->getOversamplingFactor();
        uiOversampledRate.store (osSr, std::memory_order_relaxed);
        irMailbox.consume (userCabinet);
        userCabinet.prepare ({ sampleRate, (juce::uint32) preparedBlock, (juce::uint32) numCh });
        userCabinet.reset();
        irWet.setSize ((int) numCh, preparedBlock);
        irBlend.reset (baseSr, .025);
        irBlend.setCurrentAndTargetValue (cabSourceParam->load() > .5f && userCabinet.getCurrentIRSize() > 1 ? 1.0f : 0.0f);
        micBlend.reset (baseSr, .025);
        micBlend.setCurrentAndTargetValue (micBlendParam->load());
        cabinetGain.reset (baseSr, .02);
        cabinetGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (cabGainParam->load()));

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto i = (size_t) ch;
            inputHP[i].makeHighpass (osSr, 70.0f, 0.707f);
            boostHP[i].makeHighpass (osSr, 720.0f, 0.707f);
            brightCap[i].makeHighShelf (osSr, 3000.0f, 0.0f);
            interHP1[i].makeHighpass (osSr, 60.0f, 0.707f);
            interHP2[i].makeHighpass (osSr, 45.0f, 0.707f);
            interLP1[i].makeLowpass (osSr, 7000.0f, 0.707f);
            interLP2[i].makeLowpass (osSr, 7000.0f, 0.707f);
            interLP3[i].makeLowpass (osSr, 7200.0f, 0.707f);
            dcBlock[i].makeHighpass (osSr, 18.0f, 0.707f);
            for (auto* f : { &low[i], &mid[i], &high[i], &presence[i], &reson[i],
                             &cabHP1[i], &cabHP2[i], &cabScoop[i], &cabPres[i], &cabLP1[i], &cabLP2[i] })
                f->reset();
            inputHP[i].reset(); boostHP[i].reset(); brightCap[i].reset();
            interHP1[i].reset(); interHP2[i].reset();
            interLP1[i].reset(); interLP2[i].reset(); interLP3[i].reset(); dcBlock[i].reset();
            gateEnv[i].prepare (osSr); gateEnv[i].reset(); gateEnv[i].setTimes (1.0f, 80.0f);
            gridEnv[i].prepare (osSr); gridEnv[i].reset(); gridEnv[i].setTimes (3.0f, 65.0f);
            sagEnv[i].prepare (osSr); sagEnv[i].reset(); sagEnv[i].setTimes (8.0f, 180.0f);
            speakerEnv[i].prepare (osSr); speakerEnv[i].reset(); speakerEnv[i].setTimes (2.0f, 72.0f);
            tightHP[i].makeHighpass (osSr, 220.0f, .707f); tightHP[i].reset();
            deliveryHP[i].reset(); deliveryLP[i].reset(); finalDC[i].reset();
            finalDC[i].makeHighpass (baseSr, 12.0f, .707f);
        }
        tightGateDetector.prepare (osSr);
        tightGateDetector.reset();
        tightGateDetector.setTimes (.10f, 4.0f);
        gateGain = 0.0f; gateOpen = false; gateHoldRemaining = 0;

        for (auto& pedal : pedals)
            pedal.prepare (osSr);
        for (int slot = 0; slot < pedalSlotCount; ++slot)
        {
            pedalEnabled[(size_t) slot].reset (osSr, .005);
            pedalEnabled[(size_t) slot].setCurrentAndTargetValue (pedalEnabledParam[(size_t) slot]->load());
            const auto i = (size_t) slot;
            for (auto* value : { &pedalAmountSmooth[i], &pedalToneSmooth[i], &pedalMixSmooth[i], &pedalLevelSmooth[i] })
                value->reset (osSr, .02);
            pedalAmountSmooth[i].setCurrentAndTargetValue (pedalAmountParam[i]->load());
            pedalToneSmooth[i].setCurrentAndTargetValue (pedalToneParam[i]->load());
            pedalMixSmooth[i].setCurrentAndTargetValue (pedalMixParam[i]->load());
            pedalLevelSmooth[i].setCurrentAndTargetValue (pedalLevelParam[i]->load());
        }
        transformerState.fill (0.0f);
        for (auto& history : cabinetHistory) history.fill (0.0f);
        cabinetWrite.fill (0);
        buildCabinetKernels();

        const int roomSamples = juce::jmax (2, (int) std::lround (baseSr * 0.013));
        for (auto& delay : roomDelay)
            delay.assign ((size_t) roomSamples, 0.0f);
        roomTone.fill (0.0f);
        roomWrite = 0;
        uiSagReduction.store (0.0f, std::memory_order_relaxed);
        uiPowerReduction.store (0.0f, std::memory_order_relaxed);

        verb.prepare (baseSr);
        verb.setRoomSize (0.44f);
        verb.setLowCut (180.0f);
        verb.setModulation (1.2f);
        verb.setParams (0.54f, 0.45f, 1.0f, 0.0f);
        verb.reset();
        verbWasActive = false;
        driveGain.reset (osSr, 0.02);
        outLevel.reset (osSr, 0.02);
        driveGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (driveParam->load()));
        outLevel.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        for (auto* value : { &inputGain, &tightGain, &masterValue, &powerValue, &boostValue, &biasValue, &sagValue })
            value->reset (osSr, .02);
        inputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (inputParam->load()));
        tightGain.setCurrentAndTargetValue (tightParam->load());
        masterValue.setCurrentAndTargetValue (masterParam->load());
        powerValue.setCurrentAndTargetValue (powerParam->load());
        boostValue.setCurrentAndTargetValue (boostParam->load());
        biasValue.setCurrentAndTargetValue (biasParam->load());
        sagValue.setCurrentAndTargetValue (sagParam->load());
    }

    juce::AudioProcessorEditor* AmpSimProcessor::createEditor() { return new AmpEditor (*this); }

    void AmpSimProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        if (oversampler == nullptr || buffer.getNumChannels() == 0) return;
        // An upstream plugin's invalid sample must not poison persistent FIR,
        // cabinet or feedback histories for the rest of the session.
        for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
            for (int n = 0; n < buffer.getNumSamples(); ++n)
            {
                const float value = buffer.getSample (ch, n);
                buffer.setSample (ch, n, std::isfinite (value) ? juce::jlimit (-64.0f, 64.0f, value) : 0.0f);
            }
        irMailbox.consume (userCabinet);
        // Hosts may exceed their advertised maximum: the bypass helper hands the
        // amp at most one prepared block at a time, as views onto the host's
        // buffer, so the oversampler is never resized.
        processWithLatencyMatchedBypass (buffer, [this] (juce::AudioBuffer<float>& block)
        {
            juce::AudioBuffer<float> chunk (block.getArrayOfWritePointers(),
                juce::jmin (2, block.getNumChannels()), 0, block.getNumSamples());
            processChunk (chunk);
        });
    }

    void AmpSimProcessor::processChunk (juce::AudioBuffer<float>& buffer)
    {
        juce::ScopedNoDenormals noDenormals;
        if (oversampler == nullptr) return;

        driveGain.setTargetValue (juce::Decibels::decibelsToGain (driveParam->load()));
        outLevel.setTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        inputGain.setTargetValue (juce::Decibels::decibelsToGain (inputParam->load()));
        tightGain.setTargetValue (tightParam->load());
        masterValue.setTargetValue (masterParam->load());
        powerValue.setTargetValue (powerParam->load());
        boostValue.setTargetValue (boostParam->load());
        biasValue.setTargetValue (biasParam->load());
        sagValue.setTargetValue (sagParam->load());
        micBlend.setTargetValue (micBlendParam->load());
        cabinetGain.setTargetValue (juce::Decibels::decibelsToGain (cabGainParam->load()));

        const float gateThr = gateParam->load();
        const int channel = juce::jlimit (0, 3, (int) channelParam->load());
        const bool metalGate = gateModeParam->load() > .5f;
        const bool gateOff = gateThr <= -79.95f;
        const float gateThreshold = juce::Decibels::decibelsToGain (gateThr);
        const int holdSamples = (int) (osSr * gateHoldParam->load() * .001);
        const float gateAttack = 1.0f - std::exp (-1.0f / ((float) osSr * .0002f));
        const float gateRelease = 1.0f - std::exp (-1.0f / ((float) osSr * gateReleaseParam->load() * .001f));
        const float bass = bassParam->load(), midDb = midParam->load(), treble = trebleParam->load();
        const float pres = presenceParam->load(), res = resonParam->load();
        const int   cabIdx = (int) cabParam->load(), micIdx = (int) micParam->load();
        const float reverbMix = reverbParam->load(), roomMix = roomParam->load();
        const float cabinetLow = cabLowParam->load(), cabinetHigh = cabHighParam->load();
        const bool  cabOn = cabIdx > 0;
        const CabVoice cv = voiceFor (cabIdx, micIdx);
        static constexpr float inputCutoffs[]       { 55.0f, 70.0f, 95.0f, 58.0f };
        static constexpr float interHp1Cutoffs[]    { 28.0f, 75.0f, 115.0f, 42.0f };
        static constexpr float interHp2Cutoffs[]    { 22.0f, 60.0f,  90.0f, 35.0f };
        static constexpr float interCutoffs[]       { 10500.0f, 6400.0f, 5800.0f, 4800.0f };
        static constexpr float toneMidFrequencies[] { 520.0f, 720.0f, 780.0f, 540.0f };
        const float driveNorm = juce::jlimit (0.0f, 1.0f, driveParam->load() / 40.0f);
        std::array<int, pedalSlotCount> pedalTypes {}, pedalPositions {};
        std::array<float, pedalSlotCount> pedalAmounts {}, pedalTones {}, pedalMixes {}, pedalLevels {};
        for (int slot = 0; slot < pedalSlotCount; ++slot)
        {
            pedalTypes[(size_t) slot] = juce::jlimit (
                0, 9, (int) pedalTypeParam[(size_t) slot]->load());
            pedalPositions[(size_t) slot] = juce::jlimit (
                0, 1, (int) pedalWhereParam[(size_t) slot]->load());
            pedalAmountSmooth[(size_t) slot].setTargetValue (pedalAmountParam[(size_t) slot]->load());
            pedalToneSmooth[(size_t) slot].setTargetValue (pedalToneParam[(size_t) slot]->load());
            pedalMixSmooth[(size_t) slot].setTargetValue (pedalMixParam[(size_t) slot]->load());
            pedalLevelSmooth[(size_t) slot].setTargetValue (pedalLevelParam[(size_t) slot]->load());
            pedals[(size_t) slot].setType (pedalTypes[(size_t) slot]);
            pedalEnabled[(size_t) slot].setTargetValue (pedalEnabledParam[(size_t) slot]->load());
        }

        // The passive-style controls deliberately interact: increasing bass loads the mid branch,
        // while strong mid settings reduce the apparent bass/treble range. Channel-specific centre
        // frequencies keep the four head architectures from being gain variants of one circuit.
        const float interactiveBass = bass - midDb * 0.14f + treble * 0.035f;
        const float interactiveMid = midDb - bass * 0.10f - treble * 0.07f;
        const float interactiveTreble = treble - midDb * 0.09f + bass * 0.025f;

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto i = (size_t) ch;
            inputHP[i].makeHighpass (osSr, inputCutoffs[channel], 0.707f);
            boostHP[i].makeHighpass (osSr, 720.0f, 0.707f);
            brightCap[i].makeHighShelf (osSr, channel == 0 ? 3100.0f : 2400.0f,
                                        channel == 0 ? (2.0f * (1.0f - driveNorm))
                                                     : (channel == 1 ? (3.2f * (1.0f - driveNorm)) : 0.0f));
            interHP1[i].makeHighpass (osSr, interHp1Cutoffs[channel], 0.707f);
            interHP2[i].makeHighpass (osSr, interHp2Cutoffs[channel], 0.707f);
            interLP1[i].makeLowpass (osSr, interCutoffs[channel], 0.707f);
            interLP2[i].makeLowpass (osSr, interCutoffs[channel], 0.707f);
            interLP3[i].makeLowpass (osSr, interCutoffs[channel] * 0.92f, 0.707f);
            low[i].makeLowShelf  (osSr, channel == 2 ? 105.0f : 120.0f, interactiveBass);
            mid[i].makePeak      (osSr, toneMidFrequencies[channel],
                                  channel == 2 ? 0.82f : 0.68f, interactiveMid);
            high[i].makeHighShelf(osSr, channel == 0 ? 2850.0f : 3200.0f,
                                  interactiveTreble);
            presence[i].makeHighShelf (osSr, 3500.0f, pres);
            reson[i].makePeak    (osSr, 100.0f, 1.2f, res);
            if (cabOn)
            {
                cabHP1[i].makeHighpass (baseSr, cv.hp, 0.707f);
                cabHP2[i].makeHighpass (baseSr, cv.hp, 0.707f);
                cabScoop[i].makePeak   (baseSr, cv.scoopF, 1.0f, cv.scoopDb);
                cabPres[i].makePeak    (baseSr, cv.presF, 1.2f, cv.presDb);
                cabLP1[i].makeLowpass  (baseSr, cv.lp, 0.707f);
                cabLP2[i].makeLowpass  (baseSr, cv.lp, 0.707f);
            }
            deliveryHP[i].makeHighpass (baseSr, cabinetLow, .707f);
            deliveryLP[i].makeLowpass (baseSr, std::min ((float) baseSr * .45f, cabinetHigh), .707f);
        }

        juce::dsp::AudioBlock<float> block (buffer);
        auto os = oversampler->processSamplesUp (block);

        const int osNum = (int) os.getNumSamples();
        const int numCh = (int) juce::jmin ((size_t) 2, os.getNumChannels());
        float* chans[2] = { numCh > 0 ? os.getChannelPointer (0) : nullptr,
                            numCh > 1 ? os.getChannelPointer (1) : nullptr };
        float maximumSagReduction = 0.0f, maximumPowerReduction = 0.0f;
        float inputPeak = 0.0f;
        float naturalGateGain = 1.0f;      // the Natural gate's lowest gain this block, for the editor

        for (int n = 0; n < osNum; ++n)
        {
            const float d  = driveGain.getNextValue();
            const float lv = outLevel.getNextValue();
            const float inGain = inputGain.getNextValue();
            const float tight = tightGain.getNextValue();
            const float master = masterValue.getNextValue(), power = powerValue.getNextValue();
            const float boost = boostValue.getNextValue(), bias = biasValue.getNextValue(), sag = sagValue.getNextValue();
            std::array<float, pedalSlotCount> enabled {};
            for (int slot = 0; slot < pedalSlotCount; ++slot)
            {
                enabled[(size_t) slot] = pedalEnabled[(size_t) slot].getNextValue();
                pedalAmounts[(size_t) slot] = pedalAmountSmooth[(size_t) slot].getNextValue();
                pedalTones[(size_t) slot] = pedalToneSmooth[(size_t) slot].getNextValue();
                pedalMixes[(size_t) slot] = pedalMixSmooth[(size_t) slot].getNextValue();
                pedalLevels[(size_t) slot] = pedalLevelSmooth[(size_t) slot].getNextValue();
            }
            float detector = 0.0f;
            for (int ch = 0; ch < numCh; ++ch) detector = std::max (detector, std::abs (chans[ch][n] * inGain));
            inputPeak = std::max (inputPeak, detector);
            const float gateEnvelope = tightGateDetector.process (detector);
            if (gateEnvelope >= gateThreshold)
            { gateOpen = true; gateHoldRemaining = holdSamples; }
            else if (gateEnvelope < gateThreshold * .5f)
            {
                if (gateHoldRemaining > 0) --gateHoldRemaining;
                else gateOpen = false;
            }
            const float gateTarget = gateOff || gateOpen ? 1.0f : 0.0f;
            gateGain += (gateTarget - gateGain) * (gateTarget > gateGain ? gateAttack : gateRelease);

            for (int ch = 0; ch < numCh; ++ch)
            {
                const auto i = (size_t) ch;
                float x = chans[ch][n] * inGain;

                // Noise gate (on the dry input).
                const float env   = gateEnv[i].process (std::abs (x));
                const float envDb = juce::Decibels::gainToDecibels (env, -100.0f);
                if (! gateOff)
                {
                    if (metalGate)
                        x *= gateGain;
                    else
                    {
                        const float expander = juce::Decibels::decibelsToGain (
                            dsp::expanderGainDb (envDb, gateThr, 8.0f, -80.0f));
                        naturalGateGain = std::min (naturalGateGain, expander);
                        x *= expander;
                    }
                }

                x = inputHP[i].process (x);
                for (int slot = 0; slot < pedalSlotCount; ++slot)
                    if (pedalPositions[(size_t) slot] == 0)
                    {
                        const float wet = pedals[(size_t) slot].process (
                            ch, pedalTypes[(size_t) slot], x,
                            pedalAmounts[(size_t) slot], pedalTones[(size_t) slot],
                            pedalMixes[(size_t) slot], pedalLevels[(size_t) slot]);
                        x += (wet - x) * enabled[(size_t) slot];
                    }
                const float tightSignal = tightHP[i].process (x);
                x += (tightSignal - x) * tight * .88f;
                if (boost > 0.0001f)
                {
                    const float tightened = boostHP[i].process (x);
                    x += (tightened - x) * (boost * 0.98f);
                    x *= 1.0f + boost * 1.65f;
                }
                x *= d;

                static constexpr float firstStage[]  { 0.72f, 1.02f, 1.24f, 1.72f };
                static constexpr float secondStage[] { 0.56f, 0.88f, 1.12f, 1.36f };
                static constexpr float thirdStage[]  { 0.34f, 0.66f, 0.96f, 1.18f };
                static constexpr float baseBias[]    { 0.06f, 0.16f, 0.10f, 0.24f };
                static constexpr float stageAsym[]   { 0.18f, 0.42f, 0.32f, 0.58f };

                if (channel == 0 || channel == 1)
                    x = brightCap[i].process (x);
                const float gridShift = std::tanh (gridEnv[i].process (std::abs (x)) * 0.5f)
                    * (channel == 0 ? 0.06f : (channel == 2 ? 0.14f : 0.18f));
                const float offset = baseBias[channel] + bias * 0.24f + gridShift;
                x = triodeShape (x, firstStage[channel], offset, stageAsym[channel]);
                x = interHP1[i].process (x);
                x = interLP1[i].process (x);
                x = triodeShape (x, secondStage[channel], -offset * 0.35f, stageAsym[channel] * 0.75f);
                x = interHP2[i].process (x);
                x = interLP2[i].process (x);
                const float thirdOffset = offset * (channel == 2 ? 0.20f : 0.38f);
                x = triodeShape (x, thirdStage[channel], thirdOffset, stageAsym[channel] * 0.85f);
                if (channel == 2)
                    x = triodeShape (x, 1.06f, -0.05f, 0.22f); // 4th tight metal cold-clipper stage
                x = interLP3[i].process (x);
                x = dcBlock[i].process (x);

                x = low[i].process (x);
                x = mid[i].process (x);
                x = high[i].process (x);
                // Suppress amplified pickup noise before the effects loop so
                // delay/chorus tails survive a tight stop on the guitar input.
                if (metalGate && ! gateOff) x *= gateGain;

                for (int slot = 0; slot < pedalSlotCount; ++slot)
                    if (pedalPositions[(size_t) slot] == 1)
                    {
                        const float wet = pedals[(size_t) slot].process (
                            ch, pedalTypes[(size_t) slot], x,
                            pedalAmounts[(size_t) slot], pedalTones[(size_t) slot],
                            pedalMixes[(size_t) slot], pedalLevels[(size_t) slot]);
                        x += (wet - x) * enabled[(size_t) slot];
                    }

                x *= (0.18f + master * 1.82f) * std::min (1.0f, master / .08f);
                if (sag > 0.0001f)
                {
                    const float envelope = sagEnv[i].process (std::abs (x));
                    const float sagGain = 1.0f / (1.0f + sag * envelope * 2.8f);
                    maximumSagReduction = std::max (maximumSagReduction, 1.0f - sagGain);
                    x *= sagGain;
                }

                // A mismatched push-pull pair supplies phase-inverter/power-stage character.
                // The clean path remains available at Power=0; higher settings progressively
                // introduce crossover asymmetry, transformer memory and speaker compression.
                const float powerGain = 0.92f + power * 3.1f;
                const float upper = std::tanh (x * powerGain + 0.022f) - std::tanh (0.022f);
                const float lower = std::tanh (x * powerGain * 0.965f - 0.016f)
                                  - std::tanh (-0.016f);
                const float pushPull = upper * 0.515f + lower * 0.485f;
                x += (pushPull - x) * power;

                const float transformerCoefficient = 1.0f - std::exp (
                    -6.28318530718f * 115.0f / (float) osSr);
                transformerState[i] += (x - transformerState[i]) * transformerCoefficient;
                const float magneticInput = x + transformerState[i] * power * 0.18f;
                const float transformerDrive = 1.0f + power * 0.55f;
                const float magnetic = std::tanh (magneticInput * transformerDrive)
                                     / std::tanh (transformerDrive);
                x += (magnetic - x) * power * 0.48f;

                const float speakerLevel = speakerEnv[i].process (std::abs (x));
                const float speakerGain = 1.0f / (1.0f + power * speakerLevel * 0.72f);
                maximumPowerReduction = std::max (maximumPowerReduction, 1.0f - speakerGain);
                x *= speakerGain;
                x = reson[i].process (x);              // power-amp low resonance
                x = presence[i].process (x);           // negative-feedback presence branch

                chans[ch][n] = x * lv;
            }
        }

        oversampler->processSamplesDown (block);
        uiSagReduction.store (maximumSagReduction, std::memory_order_relaxed);
        uiPowerReduction.store (maximumPowerReduction, std::memory_order_relaxed);
        uiInputPeak.store (inputPeak, std::memory_order_relaxed);
        uiGateGain.store (gateOff ? 1.0f : (metalGate ? gateGain : naturalGateGain),
                          std::memory_order_relaxed);

        // Both cabinet branches keep running so selecting an IR crossfades
        // complete cabinet responses, without a moment of uncabineted fizz.
        for (int ch = 0; ch < numCh; ++ch)
            irWet.copyFrom (ch, 0, buffer, ch, 0, buffer.getNumSamples());
        auto wetBlock = juce::dsp::AudioBlock<float> (irWet).getSubBlock (0, (size_t) buffer.getNumSamples());
        juce::dsp::ProcessContextReplacing<float> irContext (wetBlock);
        userCabinet.process (irContext);
        irBlend.setTargetValue (cabSourceParam->load() > .5f && userCabinet.getCurrentIRSize() > 1 ? 1.0f : 0.0f);
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            const float blend = irBlend.getNextValue();
            const float cabinetLevel = cabinetGain.getNextValue();
            micBlend.getNextValue();
            for (int ch = 0; ch < numCh; ++ch)
            {
                const auto i = (size_t) ch;
                float value = buffer.getSample (ch, sample);
                if (cabOn)
                {
                    value = cabHP1[i].process (value); value = cabHP2[i].process (value);
                    value = cabScoop[i].process (value); value = cabPres[i].process (value);
                    value = cabLP1[i].process (value); value = cabLP2[i].process (value);
                    value = processCabinetKernel (ch, value, cabIdx, micIdx);
                }
                value += (irWet.getSample (ch, sample) - value) * blend;
                value *= cabinetLevel;
                const float highPassed = deliveryHP[i].process (value);
                if (cabinetLow > 20.05f) value = highPassed;
                const float lowPassed = deliveryLP[i].process (value);
                if (cabinetHigh < 19999.0f) value = lowPassed;
                buffer.setSample (ch, sample, value);
            }
        }

        // A short, dark early reflection provides a continuously variable room-mic perspective
        // without an external IR dependency. Zero is an exact dry-cab bypass.
        if (! roomDelay[0].empty())
        {
            const int outCh = buffer.getNumChannels();
            auto* left = buffer.getWritePointer (0);
            auto* right = outCh > 1 ? buffer.getWritePointer (1) : nullptr;
            const int delaySize = (int) roomDelay[0].size();
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            {
                const float dryLeft = left[sample];
                const float delayedLeft = roomDelay[0][(size_t) roomWrite];
                roomDelay[0][(size_t) roomWrite] = dryLeft;
                roomTone[0] += (delayedLeft - roomTone[0]) * 0.22f;
                if (right != nullptr)
                {
                    const float dryRight = right[sample];
                    const float delayedRight = roomDelay[1][(size_t) roomWrite];
                    roomDelay[1][(size_t) roomWrite] = dryRight;
                    roomTone[1] += (delayedRight - roomTone[1]) * 0.22f;
                    left[sample] = dryLeft * (1.0f - roomMix * 0.08f)
                                 + (roomTone[0] * 0.78f + roomTone[1] * 0.22f) * roomMix * 0.38f;
                    right[sample] = dryRight * (1.0f - roomMix * 0.08f)
                                  + (roomTone[1] * 0.78f + roomTone[0] * 0.22f) * roomMix * 0.38f;
                }
                else
                    left[sample] = dryLeft * (1.0f - roomMix * 0.08f)
                                 + roomTone[0] * roomMix * 0.38f;
                roomWrite = (roomWrite + 1) % delaySize;
            }
        }

        // Bypass the FDN tank cleanly at Mix=0 to guarantee exact dry stereo
        // isolation, and reset once on transition so automated tails never return.
        if (reverbMix > 1.0e-4f)
        {
            verb.setParams (0.54f, 0.45f, 1.0f, reverbMix);
            const int outCh = buffer.getNumChannels();
            auto* L = buffer.getWritePointer (0);
            auto* R = outCh > 1 ? buffer.getWritePointer (1) : nullptr;
            for (int n = 0; n < buffer.getNumSamples(); ++n)
            {
                float l = L[n];
                float r = R != nullptr ? R[n] : l;
                verb.process (l, r);
                L[n] = l;
                if (R != nullptr) R[n] = r;
            }
            verbWasActive = true;
        }
        else if (verbWasActive)
        {
            verb.reset();
            verbWasActive = false;
        }
        for (int ch = 0; ch < numCh; ++ch)
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            {
                float value = finalDC[(size_t) ch].process (buffer.getSample (ch, sample));
                const float magnitude = std::abs (value);
                if (magnitude > .98f)
                    value = std::copysign (.98f + .02f * std::tanh ((magnitude - .98f) * 50.0f), value);
                buffer.setSample (ch, sample, value);
            }
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
 {
     return new dishsoap::AmpSimProcessor();
 }
#endif
