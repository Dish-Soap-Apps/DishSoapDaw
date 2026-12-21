#include "TapeMachine.h"
#include "TapeMachineEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout TapeMachineProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "tapeType", 1 }, "Tape Formulation",
            StringArray { "Studio", "Ferric", "Chrome", "Cassette" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "speed", 1 }, "Tape Speed",
            StringArray { "7.5 ips", "15 ips", "30 ips" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "input", 1 }, "Input",
            NormalisableRange<float> (-18.0f, 12.0f, 0.1f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "drive", 1 }, "Record Drive",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "bias", 1 }, "Bias",
            NormalisableRange<float> (-0.5f, 0.5f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "compression", 1 }, "Tape Compression",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.24f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "headBump", 1 }, "Head Bump",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.22f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "wear", 1 }, "Tape Wear",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.08f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "wow", 1 }, "Wow",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.06f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "flutter", 1 }, "Flutter",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.05f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "hiss", 1 }, "Hiss",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.015f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "dropout", 1 }, "Dropouts",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "splice", 1 }, "Splice Damage",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stereo", 1 }, "Stereo Drift",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18.0f, 6.0f, 0.1f), 0.0f));
        return result;
    }

    TapeMachineProcessor::TapeMachineProcessor()
        : PluginBase ("Dish Soap Tape Machine", layout(), false)
    {
        typeParam = apvts.getRawParameterValue ("tapeType");
        speedParam = apvts.getRawParameterValue ("speed");
        inputParam = apvts.getRawParameterValue ("input");
        driveParam = apvts.getRawParameterValue ("drive");
        biasParam = apvts.getRawParameterValue ("bias");
        compressionParam = apvts.getRawParameterValue ("compression");
        bumpParam = apvts.getRawParameterValue ("headBump");
        wearParam = apvts.getRawParameterValue ("wear");
        wowParam = apvts.getRawParameterValue ("wow");
        flutterParam = apvts.getRawParameterValue ("flutter");
        hissParam = apvts.getRawParameterValue ("hiss");
        dropoutParam = apvts.getRawParameterValue ("dropout");
        spliceParam = apvts.getRawParameterValue ("splice");
        stereoParam = apvts.getRawParameterValue ("stereo");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");

        auto p = [] (const char* name, float type, float speed, float input,
                     float drive, float bias, float compression, float bump,
                     float wear, float wow, float flutter, float hiss,
                     float dropout, float splice, float stereo, float mix, float output)
        {
            return FactoryPreset { name, {
                { "tapeType", type }, { "speed", speed }, { "input", input },
                { "drive", drive }, { "bias", bias }, { "compression", compression },
                { "headBump", bump }, { "wear", wear }, { "wow", wow },
                { "flutter", flutter }, { "hiss", hiss }, { "dropout", dropout },
                { "splice", splice }, { "stereo", stereo }, { "mix", mix },
                { "output", output }
            } };
        };

        factoryPresets = {
            p ("Init",             0, 1,  0.0f, .25f,  .00f, .24f, .22f, .08f, .06f, .05f, .015f, .00f, .00f, .35f, 1.00f, -1.0f),
            p ("Studio Master",    0, 2, -1.0f, .18f,  .01f, .14f, .14f, .02f, .01f, .02f, .000f, .00f, .00f, .12f, 1.00f,  0.8f),
            p ("Two Inch Glue",    0, 1,  1.5f, .38f,  .02f, .46f, .32f, .10f, .04f, .04f, .008f, .00f, .00f, .18f, 1.00f, -2.9f),
            p ("Vocal Polish",     2, 2, -0.5f, .24f, -.02f, .30f, .12f, .04f, .03f, .03f, .003f, .00f, .00f, .16f, .82f,  1.0f),
            p ("Drum Bus Iron",    1, 1,  1.0f, .55f,  .04f, .58f, .48f, .13f, .03f, .04f, .006f, .00f, .00f, .10f, 1.00f, -4.1f),
            p ("Bass Rounder",     1, 1,  0.0f, .42f, -.03f, .44f, .72f, .12f, .02f, .02f, .003f, .00f, .00f, .08f, 1.00f, -3.4f),
            p ("Mix Cassette",     3, 1, -2.0f, .34f,  .06f, .38f, .28f, .36f, .12f, .13f, .060f, .03f, .02f, .42f, .82f, -1.0f),
            p ("Chrome Sheen",     2, 2,  0.0f, .30f, -.04f, .24f, .10f, .03f, .02f, .03f, .004f, .00f, .00f, .22f, 1.00f, -0.9f),
            p ("Ferric Punch",     1, 1,  1.5f, .50f,  .05f, .42f, .45f, .10f, .02f, .03f, .010f, .00f, .00f, .12f, 1.00f, -4.7f),
            p ("Thirty IPS Air",   0, 2, -0.5f, .16f,  .00f, .12f, .06f, .00f, .01f, .02f, .000f, .00f, .00f, .20f, 1.00f,  0.6f),
            p ("Seven IPS Weight", 1, 0, -1.0f, .38f,  .02f, .36f, .82f, .20f, .05f, .06f, .015f, .00f, .00f, .16f, 1.00f, -3.0f),
            p ("Soft Saturation",  0, 1, -2.0f, .48f,  .01f, .52f, .28f, .08f, .02f, .02f, .002f, .00f, .00f, .10f, .74f,  0.2f),
            p ("Hot Print",        1, 1,  4.0f, .78f,  .06f, .72f, .55f, .14f, .04f, .06f, .012f, .00f, .00f, .14f, 1.00f, -5.5f),
            p ("Overbiased",       0, 2,  0.0f, .45f,  .38f, .34f, .18f, .12f, .03f, .04f, .004f, .00f, .00f, .15f, 1.00f, -1.7f),
            p ("Underbiased Bite", 1, 1, -1.0f, .52f, -.34f, .26f, .22f, .18f, .04f, .05f, .008f, .00f, .00f, .12f, 1.00f, -2.1f),
            p ("Gentle Wobble",    2, 1, -1.0f, .22f,  .00f, .20f, .18f, .12f, .28f, .18f, .008f, .00f, .00f, .46f, .88f,  0.7f),
            p ("Seasick Reel",     1, 0, -2.0f, .34f,  .04f, .30f, .34f, .38f, .84f, .38f, .030f, .05f, .02f, .74f, .92f, -1.8f),
            p ("Old Documentary",  3, 0, -3.0f, .36f,  .08f, .34f, .40f, .58f, .36f, .30f, .100f, .10f, .12f, .52f, .90f, -1.5f),
            p ("Dusty Archive",    1, 0, -3.0f, .28f, -.05f, .26f, .38f, .70f, .22f, .24f, .140f, .22f, .18f, .48f, .94f, -0.5f),
            p ("Splice Theatre",   3, 0, -4.0f, .44f,  .10f, .38f, .50f, .62f, .34f, .42f, .120f, .32f, .82f, .68f, 1.00f, -2.1f),
            p ("Dropout Bloom",    2, 1, -2.0f, .26f,  .00f, .28f, .20f, .35f, .20f, .28f, .045f, .78f, .08f, .86f, .88f,  0.5f),
            p ("Broken Walkman",   3, 0, -5.0f, .62f,  .16f, .46f, .46f, .88f, .76f, .72f, .220f, .62f, .62f, .92f, 1.00f, -1.8f),
            p ("Ghost Transfer",   1, 0, -5.0f, .18f, -.10f, .20f, .30f, .82f, .48f, .54f, .180f, .48f, .36f, 1.00f, .76f,  2.7f),
            p ("Museum Emergency", 3, 0, -6.0f, .72f,  .22f, .64f, .64f, 1.00f, 1.00f, 1.00f, .300f, 1.00f, 1.00f, 1.00f, 1.00f, -1.0f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    void TapeMachineProcessor::resetSmoother (juce::SmoothedValue<float>& smoother,
                                               float value, double seconds)
    {
        smoother.reset (sr, seconds);
        smoother.setCurrentAndTargetValue (value);
    }

    void TapeMachineProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = juce::jmax (8000.0, sampleRate);
        transportLatency = juce::jmax (8, (int) std::round (sr * 0.006));
        setLatencySamples (transportLatency);
        const int maximumDelay = (int) std::ceil (sr * 0.012) + 16;
        for (auto& delay : wetDelay) delay.prepare (maximumDelay);
        for (auto& delay : dryDelay) delay.prepare (maximumDelay);
        for (auto& filter : headBumpFilter) filter.reset();
        magneticMemory.fill (0.0f);
        compressionEnvelope.fill (0.0f);
        bandwidthState.fill (0.0f);
        hissState.fill (0.0f);
        noisePresence.prepare (sr);
        dcInput.fill (0.0f);
        dcOutput.fill (0.0f);
        lastSpeed = -1;
        randomState = 0x54415045u;
        wowPhase = flutterPhase = reelPhase = 0.0;
        flutterWander = 0.0f;
        samplesUntilDropout = (int) (sr * 0.71);
        samplesUntilSplice = (int) (sr * 1.31);
        dropoutAge = spliceAge = 1;
        dropoutLength = spliceLength = 1;
        dropoutEventDepth = 0.0f;
        splicePolarity = 1.0f;
        for (auto& sat : tapeSaturation) sat.reset();

        resetSmoother (inputSmooth, juce::Decibels::decibelsToGain (inputParam->load()), 0.02);
        resetSmoother (driveSmooth, driveParam->load(), 0.025);
        resetSmoother (biasSmooth, biasParam->load(), 0.025);
        resetSmoother (compressionSmooth, compressionParam->load(), 0.04);
        resetSmoother (bumpSmooth, bumpParam->load(), 0.04);
        resetSmoother (wearSmooth, wearParam->load(), 0.06);
        resetSmoother (wowSmooth, wowParam->load(), 0.08);
        resetSmoother (flutterSmooth, flutterParam->load(), 0.06);
        resetSmoother (hissSmooth, hissParam->load(), 0.08);
        resetSmoother (dropoutSmooth, dropoutParam->load(), 0.08);
        resetSmoother (spliceSmooth, spliceParam->load(), 0.08);
        resetSmoother (stereoSmooth, stereoParam->load(), 0.05);
        resetSmoother (mixSmooth, mixParam->load(), 0.02);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), 0.02);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    float TapeMachineProcessor::randomUnit() noexcept
    {
        randomState ^= randomState << 13;
        randomState ^= randomState >> 17;
        randomState ^= randomState << 5;
        return (float) (randomState & 0x00ffffffu) / 16777216.0f;
    }

    float TapeMachineProcessor::protect (float sample) const noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= 0.98f) return sample;
        const float bounded = 0.98f + 0.02f * (1.0f - std::exp (-(magnitude - 0.98f) * 4.0f));
        return std::copysign (bounded, sample);
    }

    void TapeMachineProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void TapeMachineProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        const int channels = juce::jmin (2, buffer.getNumChannels());
        if (channels == 0) return;

        inputSmooth.setTargetValue (juce::Decibels::decibelsToGain (inputParam->load()));
        driveSmooth.setTargetValue (driveParam->load());
        biasSmooth.setTargetValue (biasParam->load());
        compressionSmooth.setTargetValue (compressionParam->load());
        bumpSmooth.setTargetValue (bumpParam->load());
        wearSmooth.setTargetValue (wearParam->load());
        wowSmooth.setTargetValue (wowParam->load());
        flutterSmooth.setTargetValue (flutterParam->load());
        hissSmooth.setTargetValue (hissParam->load());
        dropoutSmooth.setTargetValue (dropoutParam->load());
        spliceSmooth.setTargetValue (spliceParam->load());
        stereoSmooth.setTargetValue (stereoParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        const int type = juce::jlimit (0, 3, (int) std::round (typeParam->load()));
        const int speed = juce::jlimit (0, 2, (int) std::round (speedParam->load()));
        constexpr std::array<float, 3> bumpFrequencies { 108.0f, 76.0f, 52.0f };
        constexpr std::array<float, 3> baseCutoffs { 9200.0f, 15800.0f, 22000.0f };
        constexpr std::array<float, 3> reelRates { 0.36f, 0.72f, 1.44f };
        constexpr std::array<float, 4> driveScales { 0.82f, 1.06f, 0.70f, 1.28f };
        constexpr std::array<float, 4> memoryScales { 0.11f, 0.19f, 0.07f, 0.24f };
        constexpr std::array<float, 4> bandwidthScales { 1.00f, 0.84f, 1.10f, 0.58f };
        constexpr std::array<float, 4> noiseScales { 0.58f, 0.92f, 0.68f, 1.42f };

        if (speed != lastSpeed)
        {
            for (auto& filter : headBumpFilter)
                filter.makeBandpass (sr, bumpFrequencies[(size_t) speed], 0.82f);
            lastSpeed = speed;
        }

        const float attack = std::exp (-1.0f / (float) (sr * 0.002));
        const float release = std::exp (-1.0f / (float) (sr * 0.080));
        const float dcCoefficient = std::exp (-2.0f * juce::MathConstants<float>::pi * 9.0f / (float) sr);
        float inputPeak = 0.0f;
        float outputPeak = 0.0f;
        float currentDropoutDepth = 0.0f;
        float currentSplicePulse = 0.0f;

        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            const float inputGain = inputSmooth.getNextValue();
            const float drive = driveSmooth.getNextValue();
            const float bias = biasSmooth.getNextValue();
            const float compression = compressionSmooth.getNextValue();
            const float bump = bumpSmooth.getNextValue();
            const float wear = wearSmooth.getNextValue();
            const float wow = wowSmooth.getNextValue();
            const float flutter = flutterSmooth.getNextValue();
            const float hiss = hissSmooth.getNextValue();
            const float dropout = dropoutSmooth.getNextValue();
            const float splice = spliceSmooth.getNextValue();
            const float stereo = stereoSmooth.getNextValue();
            const float mix = mixSmooth.getNextValue();
            const float outputGain = outputSmooth.getNextValue();

            if (--samplesUntilDropout <= 0)
            {
                const float rate = 0.025f + dropout * dropout * 1.8f;
                const float unit = juce::jmax (0.0001f, randomUnit());
                samplesUntilDropout = juce::jmax (1, (int) (-std::log (unit) * (float) sr / rate));
                dropoutAge = 0;
                dropoutLength = juce::jmax (16, (int) ((0.012f + randomUnit() * 0.105f) * (float) sr));
                dropoutEventDepth = dropout * (0.28f + randomUnit() * 0.67f);
            }
            if (dropoutAge < dropoutLength)
            {
                const float phase = (float) dropoutAge++ / (float) dropoutLength;
                currentDropoutDepth = dropoutEventDepth
                    * std::pow (std::sin (juce::MathConstants<float>::pi * phase), 1.4f);
            }
            else
                currentDropoutDepth = 0.0f;

            if (--samplesUntilSplice <= 0)
            {
                const float rate = 0.015f + splice * splice * 0.72f;
                const float unit = juce::jmax (0.0001f, randomUnit());
                samplesUntilSplice = juce::jmax (1, (int) (-std::log (unit) * (float) sr / rate));
                spliceAge = 0;
                spliceLength = juce::jmax (8, (int) (sr * (0.004 + randomUnit() * 0.010)));
                splicePolarity = randomUnit() > 0.5f ? 1.0f : -1.0f;
            }
            currentSplicePulse = 0.0f;
            if (spliceAge < spliceLength)
            {
                const float time = (float) spliceAge++ / (float) sr;
                currentSplicePulse = splice * splicePolarity * std::exp (-time * 420.0f)
                    * std::sin (juce::MathConstants<float>::twoPi * 54.0f * time);
            }

            flutterWander += 0.0025f * ((randomUnit() * 2.0f - 1.0f) - flutterWander);
            const float wowWave = 0.72f * std::sin ((float) (juce::MathConstants<double>::twoPi * wowPhase))
                                + 0.28f * std::sin ((float) (juce::MathConstants<double>::twoPi * wowPhase * 0.37 + 1.2));
            const float flutterWave = std::sin ((float) (juce::MathConstants<double>::twoPi * flutterPhase))
                                    + flutterWander * 0.42f;
            const float wowSeconds = wow * (0.00012f + wear * 0.0020f);
            const float flutterSeconds = flutter * (0.00003f + wear * 0.00024f);
            const float cutoff = juce::jlimit (700.0f, (float) sr * 0.45f,
                baseCutoffs[(size_t) speed] * bandwidthScales[(size_t) type]
                * std::pow (0.16f, wear));
            const float bandwidthAlpha = 1.0f - std::exp (
                -2.0f * juce::MathConstants<float>::pi * cutoff / (float) sr);
            const float hissCutoff = juce::jlimit (1200.0f, (float) sr * 0.42f,
                                                   7200.0f * std::pow (0.42f, wear));
            const float hissAlpha = 1.0f - std::exp (
                -2.0f * juce::MathConstants<float>::pi * hissCutoff / (float) sr);

            // Hiss and splice clicks are noise the tape adds: they ride on the
            // input, so a silent track stays silent and a tail can end.
            float presenceInput = 0.0f;
            for (int channel = 0; channel < channels; ++channel)
                presenceInput = juce::jmax (presenceInput, std::abs (buffer.getSample (channel, sample)));
            const float presence = noisePresence.process (presenceInput);

            std::array<float, 2> wetSamples {};
            std::array<float, 2> drySamples {};
            for (int channel = 0; channel < channels; ++channel)
            {
                const float raw = buffer.getSample (channel, sample);
                dryDelay[(size_t) channel].write (raw);
                drySamples[(size_t) channel] = dryDelay[(size_t) channel].read ((float) transportLatency);

                const float driven = raw * inputGain;
                // The INPUT meter reads the level going onto the tape, after
                // the Input knob, so turning the knob moves the needle.
                inputPeak = juce::jmax (inputPeak, std::abs (driven));
                const float envelopeInput = std::abs (driven);
                const float envelopeCoefficient = envelopeInput > compressionEnvelope[(size_t) channel]
                    ? attack : release;
                compressionEnvelope[(size_t) channel] = envelopeInput
                    + envelopeCoefficient * (compressionEnvelope[(size_t) channel] - envelopeInput);
                const float compressionGain = 1.0f /
                    (1.0f + compression * compressionEnvelope[(size_t) channel] * 3.8f);

                const float magneticCoefficient = 1.0f - std::exp (
                    -1.0f / (float) (sr * (0.0006f + wear * 0.0032f)));
                magneticMemory[(size_t) channel] += magneticCoefficient
                    * (driven - magneticMemory[(size_t) channel]);
                const float gain = 1.0f + drive * 7.0f * driveScales[(size_t) type];
                const float biasOffset = bias * (0.18f + drive * 0.16f);
                const float hysteresis = magneticMemory[(size_t) channel]
                    * memoryScales[(size_t) type] * (0.35f + drive);
                const float zero = std::tanh (gain * biasOffset);
                const float satIn = driven + biasOffset + hysteresis / gain;
                float recorded = (tapeSaturation[(size_t) channel].process (satIn, gain) - zero)
                    / (0.82f + 0.18f * gain);
                recorded *= compressionGain * (1.0f + drive * 0.16f);
                recorded += headBumpFilter[(size_t) channel].process (recorded)
                    * bump * (0.18f + (speed == 0 ? 0.13f : 0.06f));
                bandwidthState[(size_t) channel] += bandwidthAlpha
                    * (recorded - bandwidthState[(size_t) channel]);
                recorded = bandwidthState[(size_t) channel] * (1.0f - currentDropoutDepth);
                recorded += currentSplicePulse * (0.035f + wear * 0.028f) * presence;

                const float white = randomUnit() * 2.0f - 1.0f;
                hissState[(size_t) channel] += hissAlpha * (white - hissState[(size_t) channel]);
                recorded += hissState[(size_t) channel] * hiss * noiseScales[(size_t) type] * 0.045f * presence;

                wetDelay[(size_t) channel].write (recorded);
                const float channelSign = channel == 0 ? -1.0f : 1.0f;
                const float stereoOffset = channelSign * stereo;
                const float modulation = (wowWave + stereoOffset * 0.19f
                                           * std::sin ((float) (juce::MathConstants<double>::twoPi * wowPhase + 1.4)))
                                           * wowSeconds
                    + (flutterWave + stereoOffset * 0.16f
                       * std::sin ((float) (juce::MathConstants<double>::twoPi * flutterPhase + 2.1)))
                                           * flutterSeconds;
                const float delaySamples = juce::jlimit (2.0f, (float) transportLatency * 1.92f,
                    (float) transportLatency + modulation * (float) sr);
                wetSamples[(size_t) channel] = wetDelay[(size_t) channel].readCubic (delaySamples);
            }

            if (channels > 1)
            {
                const float mid = (wetSamples[0] + wetSamples[1]) * 0.5f;
                const float side = (wetSamples[0] - wetSamples[1]) * 0.5f
                    * (0.82f + stereo * 0.58f);
                wetSamples[0] = mid + side;
                wetSamples[1] = mid - side;
            }

            for (int channel = 0; channel < channels; ++channel)
            {
                const float dcBlocked = wetSamples[(size_t) channel] - dcInput[(size_t) channel]
                    + dcCoefficient * dcOutput[(size_t) channel];
                dcInput[(size_t) channel] = wetSamples[(size_t) channel];
                dcOutput[(size_t) channel] = dcBlocked;
                float combined = (drySamples[(size_t) channel] * (1.0f - mix)
                                  + dcBlocked * mix) * outputGain;
                combined = protect (combined);
                outputPeak = juce::jmax (outputPeak, std::abs (combined));
                buffer.setSample (channel, sample, combined);
            }

            wowPhase += 0.43 / sr;
            flutterPhase += (6.7 + flutterWander * 0.8) / sr;
            reelPhase += reelRates[(size_t) speed] / sr;
            if (wowPhase >= 1.0) wowPhase -= 1.0;
            if (flutterPhase >= 1.0) flutterPhase -= 1.0;
            if (reelPhase >= 1.0) reelPhase -= 1.0;
        }

        const float oldInput = uiInputLevel.load (std::memory_order_relaxed);
        const float oldOutput = uiOutputLevel.load (std::memory_order_relaxed);
        uiInputLevel.store (juce::jmax (inputPeak, oldInput * 0.82f), std::memory_order_relaxed);
        uiOutputLevel.store (juce::jmax (outputPeak, oldOutput * 0.82f), std::memory_order_relaxed);
        uiWowPosition.store (0.5f + 0.5f * (float) std::sin (
            juce::MathConstants<double>::twoPi * wowPhase), std::memory_order_relaxed);
        uiDropoutDepth.store (currentDropoutDepth, std::memory_order_relaxed);
        uiSplicePulse.store (std::abs (currentSplicePulse), std::memory_order_relaxed);
        uiReelPhase.store ((float) reelPhase, std::memory_order_relaxed);

        for (int channel = channels; channel < buffer.getNumChannels(); ++channel)
            buffer.clear (channel, 0, buffer.getNumSamples());
    }

    juce::AudioProcessorEditor* TapeMachineProcessor::createEditor()
    {
        return new TapeMachineEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::TapeMachineProcessor();
}
#endif
