#include "SpringTank.h"
#include "SpringTankEditor.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout SpringTankProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "model", 1 }, "Tank Model", StringArray { "Compact", "Studio", "Long", "Broken" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "size", 1 }, "Tank Size", NormalisableRange<float> (.45f, 1.6f, .001f), 1.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "decay", 1 }, "Decay", NormalisableRange<float> (.2f, 8.0f, .001f, .45f), 2.4f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "tension", 1 }, "Tension", NormalisableRange<float> (0, 1, .001f), .58f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "damping", 1 }, "Damping", NormalisableRange<float> (0, 1, .001f), .42f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "dispersion", 1 }, "Dispersion", NormalisableRange<float> (0, 1, .001f), .72f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "coupling", 1 }, "Spring Coupling", NormalisableRange<float> (0, 1, .001f), .36f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "drive", 1 }, "Input Drive", NormalisableRange<float> (0, 1, .001f), .24f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "drip", 1 }, "Transient Drip", NormalisableRange<float> (0, 1, .001f), .46f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "dripTone", 1 }, "Drip Tone", NormalisableRange<float> (0, 1, .001f), .55f));
        result.add (std::make_unique<AudioParameterBool> (
            ParameterID { "kick", 1 }, "Kick Tank", false));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "predelay", 1 }, "Pre-delay", NormalisableRange<float> (0, 80, .1f, .5f), 4));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "width", 1 }, "Stereo Width", NormalisableRange<float> (0, 1, .001f), .82f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "tone", 1 }, "Output Tone", NormalisableRange<float> (800, 14000, 1, .45f), 7200));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0, 1, .001f), .38f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-18, 6, .1f), -2));
        return result;
    }

    SpringTankProcessor::SpringTankProcessor()
        : PluginBase ("Dish Soap Spring Tank", layout(), Kind::effect)
    {
        modelParam = apvts.getRawParameterValue ("model");
        sizeParam = apvts.getRawParameterValue ("size"); decayParam = apvts.getRawParameterValue ("decay");
        tensionParam = apvts.getRawParameterValue ("tension"); dampingParam = apvts.getRawParameterValue ("damping");
        dispersionParam = apvts.getRawParameterValue ("dispersion"); couplingParam = apvts.getRawParameterValue ("coupling");
        driveParam = apvts.getRawParameterValue ("drive"); dripParam = apvts.getRawParameterValue ("drip");
        dripToneParam = apvts.getRawParameterValue ("dripTone"); kickParam = apvts.getRawParameterValue ("kick");
        predelayParam = apvts.getRawParameterValue ("predelay"); widthParam = apvts.getRawParameterValue ("width");
        toneParam = apvts.getRawParameterValue ("tone"); mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output"); tailSeconds = 10.0f;

        auto p = [] (const char* name, float model, float size, float decay, float tension,
                     float damping, float dispersion, float coupling, float drive, float drip,
                     float dripTone, float predelay, float width, float tone, float mix, float output)
        {
            return FactoryPreset { name, { { "model", model }, { "size", size }, { "decay", decay },
                { "tension", tension }, { "damping", damping }, { "dispersion", dispersion },
                { "coupling", coupling }, { "drive", drive }, { "drip", drip },
                { "dripTone", dripTone }, { "kick", 0 }, { "predelay", predelay },
                { "width", width }, { "tone", tone }, { "mix", mix }, { "output", output } } };
        };
        factoryPresets = {
            p ("Init", 1, 1, 2.4f, .58f, .42f, .72f, .36f, .24f, .46f, .55f, 4, .82f, 7200, .38f, -3.1f),
            p ("Classic Splash", 1, .92f, 2.1f, .64f, .36f, .82f, .42f, .32f, .72f, .62f, 2, .88f, 8200, .44f, -.3f),
            p ("Short Guitar", 0, .62f, .72f, .72f, .58f, .55f, .20f, .42f, .28f, .48f, 0, .64f, 6200, .28f, -6.4f),
            p ("Vocal Spring", 1, .86f, 1.8f, .55f, .48f, .68f, .30f, .18f, .34f, .66f, 18, .78f, 9100, .26f, -2.7f),
            p ("Snare Drip", 0, .72f, 1.2f, .78f, .32f, .92f, .56f, .36f, 1, .78f, 1, .94f, 10500, .52f, -1.6f),
            p ("Dub Tank", 2, 1.32f, 4.8f, .42f, .62f, .84f, .76f, .66f, .72f, .30f, 26, .96f, 4400, .58f, -3.6f),
            p ("Surf Combo", 0, .70f, 1.5f, .74f, .38f, .88f, .34f, .48f, .86f, .74f, 0, .72f, 7800, .48f, -1.2f),
            p ("Studio Tank", 1, 1.08f, 2.8f, .50f, .46f, .65f, .40f, .20f, .40f, .52f, 8, .90f, 6800, .36f, -3.1f),
            p ("Long Chrome", 2, 1.52f, 6.4f, .68f, .28f, .88f, .64f, .22f, .48f, .72f, 12, 1, 11200, .46f, -.6f),
            p ("Dark Cabinet", 1, 1.16f, 3.3f, .38f, .78f, .58f, .52f, .58f, .22f, .30f, 5, .72f, 2600, .42f, -2.2f),
            p ("Bright Twang", 0, .58f, 1.1f, .90f, .14f, 1, .26f, .16f, .78f, .94f, 0, .86f, 13800, .34f, -3.9f),
            p ("Wobbly Springs", 3, 1.24f, 3.8f, .22f, .44f, 1, .88f, .72f, .64f, .42f, 6, 1, 7200, .56f, -2.5f),
            p ("Mono Tank", 1, .96f, 2.5f, .60f, .40f, .74f, .36f, .28f, .48f, .56f, 3, 0, 7400, .42f, -2.9f),
            p ("Wide Rails", 2, 1.38f, 4.2f, .62f, .34f, .86f, .58f, .30f, .56f, .68f, 14, 1, 9200, .44f, -2.6f),
            p ("Percussion Wire", 0, .54f, .55f, .86f, .26f, .94f, .18f, .38f, .92f, .82f, 0, .92f, 11800, .58f, 2.9f),
            p ("Warm Return", 1, 1.04f, 3.0f, .46f, .66f, .62f, .46f, .52f, .32f, .38f, 10, .84f, 3800, .30f, -4.4f),
            p ("Ambient Coil", 2, 1.58f, 7.2f, .32f, .52f, .96f, .82f, .26f, .36f, .50f, 38, 1, 6400, .64f, 0),
            p ("Telephone Spring", 0, .66f, 1.6f, .82f, .52f, .84f, .48f, .78f, .66f, .86f, 0, .36f, 3400, .48f, -1.2f),
            p ("Loose Bolts", 3, 1.12f, 3.1f, .12f, .36f, 1, 1, .92f, .88f, .24f, 3, .92f, 8600, .62f, -3.6f),
            p ("Under Tension", 2, 1.28f, 4.4f, .02f, .40f, .90f, .72f, .44f, .54f, .16f, 8, .88f, 5900, .50f, -1.5f),
            p ("High Tension", 1, .82f, 2.6f, 1, .22f, .98f, .52f, .24f, .76f, 1, 0, .94f, 13200, .48f, -2.5f),
            p ("Kick The Tank", 3, 1.20f, 5.2f, .26f, .38f, 1, .94f, .84f, .74f, .44f, 2, 1, 7800, .68f, -3.3f),
            p ("Feedback Coil", 2, 1.46f, 7.8f, .48f, .18f, 1, 1, .68f, .62f, .70f, 16, 1, 12400, .72f, -5.8f),
            p ("Broken Laboratory", 3, 1.6f, 8, .05f, .08f, 1, 1, 1, 1, 1, 0, 1, 14000, .84f, -5.1f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    float SpringTankProcessor::protect (float sample) noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= .98f) return sample;
        return std::copysign (.98f + .02f * (1.0f - std::exp (-(magnitude - .98f) * 4.0f)), sample);
    }

    float SpringTankProcessor::nextNoise() noexcept
    {
        randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
        return (float) (randomState & 0xffffu) / 32768.0f - 1.0f;
    }

    void SpringTankProcessor::resetSmoother (juce::SmoothedValue<float>& smoother, float value, double seconds)
    {
        smoother.reset (sr, seconds); smoother.setCurrentAndTargetValue (value);
    }

    void SpringTankProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = juce::jmax (8000.0, sampleRate);
        const int maximumSpring = (int) std::ceil (sr * .14) + 16;
        for (auto& channel : springLines)
            for (auto& line : channel) { line.prepare (maximumSpring); line.reset(); }
        for (auto& line : predelayLines) { line.prepare ((int) std::ceil (sr * .082) + 8); line.reset(); }
        for (auto& channel : dampingState) channel.fill (0);
        for (auto& channel : dispersionState) for (auto& line : channel) line.fill (0);
        toneState.fill (0); dcInput.fill (0); dcOutput.fill (0);
        inputEnvelope = dripAmplitude = kickAmplitude = 0; dripPhase = kickPhase = motionPhase = 0;
        randomState = 0x53505247u; lastKickParameter = false;
        handledKickRequests = kickRequests.load (std::memory_order_relaxed);
        resetSmoother (sizeSmooth, sizeParam->load(), .05); resetSmoother (decaySmooth, decayParam->load(), .08);
        resetSmoother (tensionSmooth, tensionParam->load(), .05); resetSmoother (dampingSmooth, dampingParam->load(), .05);
        resetSmoother (dispersionSmooth, dispersionParam->load(), .05); resetSmoother (couplingSmooth, couplingParam->load(), .05);
        resetSmoother (driveSmooth, driveParam->load(), .03); resetSmoother (dripSmooth, dripParam->load(), .04);
        resetSmoother (dripToneSmooth, dripToneParam->load(), .04); resetSmoother (predelaySmooth, predelayParam->load(), .04);
        resetSmoother (widthSmooth, widthParam->load(), .04); resetSmoother (toneSmooth, toneParam->load(), .04);
        resetSmoother (mixSmooth, mixParam->load(), .03);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), .03);
        setLatencySamples (0);
    }

    void SpringTankProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ignoreUnused (midi); juce::ScopedNoDenormals noDenormals;
        auto main = getBusBuffer (buffer, false, 0);
        const int channels = juce::jmin (2, main.getNumChannels());
        if (channels == 0) return;

        sizeSmooth.setTargetValue (sizeParam->load()); decaySmooth.setTargetValue (decayParam->load());
        tensionSmooth.setTargetValue (tensionParam->load()); dampingSmooth.setTargetValue (dampingParam->load());
        dispersionSmooth.setTargetValue (dispersionParam->load()); couplingSmooth.setTargetValue (couplingParam->load());
        driveSmooth.setTargetValue (driveParam->load()); dripSmooth.setTargetValue (dripParam->load());
        dripToneSmooth.setTargetValue (dripToneParam->load()); predelaySmooth.setTargetValue (predelayParam->load());
        widthSmooth.setTargetValue (widthParam->load()); toneSmooth.setTargetValue (toneParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        const int model = juce::jlimit (0, 3, (int) std::round (modelParam->load()));
        const bool kickNow = kickParam->load() > .5f;
        const auto requested = kickRequests.load (std::memory_order_relaxed);
        if ((kickNow && ! lastKickParameter) || requested != handledKickRequests)
        {
            kickAmplitude = juce::jmax (kickAmplitude, .9f);
            handledKickRequests = requested;
        }
        lastKickParameter = kickNow;

        constexpr std::array<float, 4> baseDelayMs { 29.7f, 37.1f, 43.9f, 53.3f };
        constexpr std::array<float, 4> injectionSigns { 1, -1, 1, -1 };
        float inputPeak = 0, outputPeak = 0, blockSpringEnergy = 0, blockDripEnergy = 0;
        std::array<float, 4> blockLineEnergy {};   // display only

        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            const float size = sizeSmooth.getNextValue(), decay = decaySmooth.getNextValue();
            const float tension = tensionSmooth.getNextValue(), damping = dampingSmooth.getNextValue();
            const float dispersion = dispersionSmooth.getNextValue(), coupling = couplingSmooth.getNextValue();
            const float drive = driveSmooth.getNextValue(), drip = dripSmooth.getNextValue();
            const float dripTone = dripToneSmooth.getNextValue(), predelay = predelaySmooth.getNextValue();
            const float width = widthSmooth.getNextValue(), outputTone = toneSmooth.getNextValue();
            const float mix = mixSmooth.getNextValue(), output = outputSmooth.getNextValue();
            std::array<float, 2> dry {}, injection {};
            float monoInput = 0;
            for (int channel = 0; channel < channels; ++channel)
            {
                dry[(size_t) channel] = main.getSample (channel, sample);
                inputPeak = juce::jmax (inputPeak, std::abs (dry[(size_t) channel]));
                monoInput += dry[(size_t) channel];
                predelayLines[(size_t) channel].write (dry[(size_t) channel]);
                const float delayed = predelayLines[(size_t) channel].read (predelay * .001f * (float) sr);
                injection[(size_t) channel] = std::tanh (delayed * (1.0f + drive * 8.0f)) / (1.0f + drive * .8f);
            }
            monoInput /= (float) channels;
            const float absoluteInput = std::abs (monoInput);
            const float oldEnvelope = inputEnvelope;
            inputEnvelope += (absoluteInput > inputEnvelope ? .08f : .0015f) * (absoluteInput - inputEnvelope);
            const float transient = juce::jmax (0.0f, inputEnvelope - oldEnvelope);
            if (transient > .0007f)
                dripAmplitude = juce::jmax (dripAmplitude, juce::jmin (1.0f, transient * 20.0f) * drip);

            const float dripFrequency = 650.0f + dripTone * 4300.0f;
            const float dripSignal = dripAmplitude * ((float) std::sin (dripPhase) + .32f * (float) std::sin (dripPhase * 2.31));
            dripPhase += juce::MathConstants<double>::twoPi * dripFrequency * (.62 + .38 * dripAmplitude) / sr;
            if (dripPhase > juce::MathConstants<double>::twoPi * 4096.0) dripPhase -= juce::MathConstants<double>::twoPi * 4096.0;
            dripAmplitude *= std::exp (-1.0f / ((.035f + dripTone * .13f) * (float) sr));

            const float kickSignal = kickAmplitude * (.52f * nextNoise() + .48f * (float) std::sin (kickPhase));
            kickPhase += juce::MathConstants<double>::twoPi * (92.0 + 310.0 * kickAmplitude) / sr;
            if (kickPhase > juce::MathConstants<double>::twoPi * 4096.0) kickPhase -= juce::MathConstants<double>::twoPi * 4096.0;
            kickAmplitude *= std::exp (-1.0f / (.18f * (float) sr));
            blockDripEnergy = juce::jmax (blockDripEnergy, std::abs (dripSignal));

            if (channels == 1) injection[1] = injection[0];
            for (int channel = 0; channel < 2; ++channel)
                injection[(size_t) channel] += dripSignal * (channel == 0 ? .18f : -.16f)
                                               + kickSignal * (channel == 0 ? .34f : -.31f);

            std::array<std::array<float, 4>, 2> dispersed {};
            std::array<float, 2> wet {};
            const float modelScale = std::array<float, 4> { .72f, 1.0f, 1.28f, 1.12f }[(size_t) model];
            const float broken = model == 3 ? 1.0f : 0.0f;
            const float dampCutoff = juce::jmin (outputTone, 1800.0f + (1.0f - damping) * 11500.0f);
            const float dampCoefficient = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * dampCutoff / (float) sr);
            for (int channel = 0; channel < 2; ++channel)
                for (int line = 0; line < 4; ++line)
                {
                    const float detune = 1.0f + (channel == 0 ? -1.0f : 1.0f) * (.006f + width * .012f);
                    const float loose = broken * .035f * (float) std::sin (motionPhase * (1.0 + line * .17) + line);
                    const float length = baseDelayMs[(size_t) line] * size * modelScale * detune
                                         * (.90f + tension * .18f + loose);
                    float value = springLines[(size_t) channel][(size_t) line].readCubic (
                        length * .001f * (float) sr);
                    auto& damp = dampingState[(size_t) channel][(size_t) line];
                    damp += dampCoefficient * (value - damp); value = damp;
                    for (int stage = 0; stage < 4; ++stage)
                    {
                        const float sign = ((line + stage) & 1) == 0 ? 1.0f : -1.0f;
                        const float coefficient = sign * (.08f + dispersion * (.10f + (float) stage * .09f));
                        auto& state = dispersionState[(size_t) channel][(size_t) line][(size_t) stage];
                        const float allpass = -coefficient * value + state;
                        state = value + coefficient * allpass; value = allpass;
                    }
                    dispersed[(size_t) channel][(size_t) line] = value;
                    blockLineEnergy[(size_t) line] = juce::jmax (blockLineEnergy[(size_t) line], std::abs (value));
                    wet[(size_t) channel] += value * injectionSigns[(size_t) line] * .34f;
                }

            for (int channel = 0; channel < 2; ++channel)
                for (int line = 0; line < 4; ++line)
                {
                    const float delaySeconds = baseDelayMs[(size_t) line] * size * modelScale * .001f;
                    const float feedback = std::pow (.001f, delaySeconds / decay);
                    const auto& rail = dispersed[(size_t) channel];
                    const std::array<float, 4> hadamard {
                        .5f * (rail[0] + rail[1] + rail[2] + rail[3]),
                        .5f * (rail[0] - rail[1] + rail[2] - rail[3]),
                        .5f * (rail[0] + rail[1] - rail[2] - rail[3]),
                        .5f * (rail[0] - rail[1] - rail[2] + rail[3])
                    };
                    const float matrix = rail[(size_t) line] * (1.0f - coupling)
                        + hadamard[(size_t) line] * coupling * .94f
                        + dispersed[(size_t) (1 - channel)][(size_t) ((line + 3) & 3)] * coupling * .06f;
                    const float input = injection[(size_t) channel] * injectionSigns[(size_t) line] * .18f;
                    springLines[(size_t) channel][(size_t) line].write (
                        std::tanh (input + matrix * feedback * (.98f + broken * .015f)));
                }

            const float mid = .5f * (wet[0] + wet[1]);
            const float side = .5f * (wet[0] - wet[1]) * width;
            wet[0] = mid + side; wet[1] = mid - side;
            float sampleSpringEnergy = 0.0f;
            const float toneCoefficient = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * outputTone / (float) sr);
            for (int channel = 0; channel < channels; ++channel)
            {
                toneState[(size_t) channel] += toneCoefficient * (wet[(size_t) channel] - toneState[(size_t) channel]);
                if (mix <= 1.0e-6f)
                {
                    dcInput[(size_t) channel] = dcOutput[(size_t) channel] = 0.0f;
                    const float result = protect (dry[(size_t) channel] * output);
                    main.setSample (channel, sample, result);
                    outputPeak = juce::jmax (outputPeak, std::abs (result));
                    continue;
                }
                const float combined = dry[(size_t) channel] * std::sqrt (juce::jmax (0.0f, 1.0f - mix))
                                     + toneState[(size_t) channel] * std::sqrt (mix);
                const float blocked = combined - dcInput[(size_t) channel] + outputDcCoefficient() * dcOutput[(size_t) channel];
                dcInput[(size_t) channel] = combined; dcOutput[(size_t) channel] = blocked;
                const float result = protect (blocked * output);
                main.setSample (channel, sample, result);
                outputPeak = juce::jmax (outputPeak, std::abs (result));
                blockSpringEnergy = juce::jmax (blockSpringEnergy, std::abs (wet[(size_t) channel]));
                sampleSpringEnergy = juce::jmax (sampleSpringEnergy, std::abs (wet[(size_t) channel]));
            }
            motionPhase += (.65 + sampleSpringEnergy * 1.4) / sr;
            if (motionPhase >= 4096.0) motionPhase -= 4096.0;
        }

        uiSpringEnergy.store (juce::jmax (blockSpringEnergy, uiSpringEnergy.load() * .88f));
        uiDripEnergy.store (juce::jmax (blockDripEnergy, uiDripEnergy.load() * .82f));
        uiKickFlash.store (juce::jmax (kickAmplitude, uiKickFlash.load() * .80f));
        uiMotionPhase.store ((float) (motionPhase - std::floor (motionPhase)));
        uiInputLevel.store (juce::jmax (inputPeak, uiInputLevel.load() * .84f));
        uiOutputLevel.store (juce::jmax (outputPeak, uiOutputLevel.load() * .84f));
        uiTankModel.store (model);
        for (size_t line = 0; line < 4; ++line)
            uiLineEnergy[line].store (juce::jmax (blockLineEnergy[line],
                                                  uiLineEnergy[line].load (std::memory_order_relaxed) * .88f),
                                      std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* SpringTankProcessor::createEditor() { return new SpringTankEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::SpringTankProcessor(); }
#endif
