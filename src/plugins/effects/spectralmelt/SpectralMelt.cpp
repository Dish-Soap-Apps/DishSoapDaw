#include "SpectralMelt.h"
#include "SpectralMeltEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout SpectralMeltProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "freeze", 1 }, "Freeze", false));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "blur", 1 }, "Spectral Blur",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "shift", 1 }, "Bin Shift",
            NormalisableRange<float> (-48.0f, 48.0f, 0.01f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "stretch", 1 }, "Harmonic Stretch",
            NormalisableRange<float> (0.50f, 2.0f, 0.001f, 0.55f), 1.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "formant", 1 }, "Formant Shift",
            NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cross", 1 }, "Cross Synthesis",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "motion", 1 }, "Formant Motion",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "rate", 1 }, "Motion Rate",
            NormalisableRange<float> (0.02f, 4.0f, 0.001f, 0.45f), 0.18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "smear", 1 }, "Phase Smear",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "feedback", 1 }, "Spectral Feedback",
            NormalisableRange<float> (0.0f, 0.94f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "stereo", 1 }, "Stereo Melt",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.70f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18.0f, 6.0f, 0.1f), 0.0f));
        return result;
    }

    SpectralMeltProcessor::SpectralMeltProcessor()
        : PluginBase ("Dish Soap Spectral Melt", layout(), Kind::effect, true)
    {
        freezeParam = apvts.getRawParameterValue ("freeze");
        blurParam = apvts.getRawParameterValue ("blur");
        shiftParam = apvts.getRawParameterValue ("shift");
        stretchParam = apvts.getRawParameterValue ("stretch");
        formantParam = apvts.getRawParameterValue ("formant");
        crossParam = apvts.getRawParameterValue ("cross");
        motionParam = apvts.getRawParameterValue ("motion");
        rateParam = apvts.getRawParameterValue ("rate");
        smearParam = apvts.getRawParameterValue ("smear");
        feedbackParam = apvts.getRawParameterValue ("feedback");
        stereoParam = apvts.getRawParameterValue ("stereo");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");
        tailSeconds = 4.0f;

        auto p = [] (const char* name, float freeze, float blur, float shift, float stretch,
                     float formant, float cross, float motion, float rate, float smear,
                     float feedback, float stereo, float mix, float output)
        {
            return FactoryPreset { name, {
                { "freeze", freeze }, { "blur", blur }, { "shift", shift }, { "stretch", stretch },
                { "formant", formant }, { "cross", cross }, { "motion", motion }, { "rate", rate },
                { "smear", smear }, { "feedback", feedback }, { "stereo", stereo },
                { "mix", mix }, { "output", output }
            } };
        };
        factoryPresets = {
            p ("Init",              0, .18f,   0, 1.00f,   0, .0f, .0f, .18f, .08f, .0f, .35f, .70f,  0.0f),
            p ("Warm Blur",         0, .62f,   0, 1.00f,  -4, .0f, .18f,.11f, .12f, .08f,.42f, .78f,  6.0f),
            p ("Ice Window",        0, .28f,  11, 1.08f,  10, .0f, .28f,.16f, .22f, .16f,.70f, .82f, -2.5f),
            p ("Downpour",          0, .42f, -19, 0.82f,  -8, .0f, .20f,.08f, .28f, .24f,.56f, .84f, -1.0f),
            p ("Harmonic Taffy",    0, .34f,   0, 1.42f,   0, .0f, .32f,.21f, .12f, .12f,.74f, .86f,  0.0f),
            p ("Compressed Choir",  0, .54f,   0, 0.68f,   7, .0f, .26f,.09f, .18f, .20f,.62f, .84f, -2.5f),
            p ("Formant River",     0, .35f,   0, 1.00f,   2, .0f, .86f,.17f, .10f, .10f,.68f, .68f,  6.0f),
            p ("Talking Glass",     0, .24f,   7, 1.16f,  12, .0f, .72f,.42f, .24f, .18f,.80f, .86f, -4.0f),
            p ("Slow Aurora",       0, .74f,   0, 1.10f,  -2, .0f, .66f,.035f,.30f, .34f,.96f, .90f, -3.0f),
            p ("Phase Fog",         0, .68f,   0, 1.00f,   0, .0f, .18f,.12f, .82f, .22f,1.0f, .88f, -3.2f),
            p ("Bin Elevator",      0, .18f,  28, 1.00f,   5, .0f, .10f,.30f, .16f, .10f,.58f, .82f, -5.0f),
            p ("Submerged Bins",    0, .42f, -34, 0.94f, -12, .0f, .34f,.10f, .32f, .26f,.74f, .88f, -0.2f),
            p ("Spectral Feedback", 0, .56f,   3, 1.06f,   3, .0f, .44f,.14f, .38f, .72f,.92f, .90f, -3.0f),
            p ("Infinite Tint",     1, .82f,   0, 1.00f,  -5, .0f, .42f,.06f, .18f, .36f,.90f,.70f, -2.8f),
            p ("Frozen Vowels",     1, .58f,   0, 1.00f,   8, .0f, .78f,.12f, .14f, .22f,.82f,.70f, -3.0f),
            p ("Frozen Constellation",1,.38f, 16, 1.34f,  14, .0f, .56f,.04f, .42f, .28f,1.0f,1.0f,  -2.5f),
            p ("Sidechain Skin",    0, .32f,   0, 1.00f,   0, .72f,.28f,.20f, .12f, .08f,.48f, .86f,  0.7f),
            p ("Cross Choir",       0, .52f,   0, 1.08f,   7,1.0f, .64f,.13f, .24f, .18f,.78f, .92f,  0.0f),
            p ("Cross Percussion",  0, .18f,  -5, 0.92f,  -4, .86f,.16f,.36f, .46f, .12f,.90f, .88f,  1.0f),
            p ("Liquid Transmitter",0, .72f,   9, 1.24f,   5, .54f,.82f,.22f, .38f, .52f,1.0f, .75f, -2.0f),
            p ("Melted Cassette",   0, .48f, -12, 0.88f,  -7, .0f, .72f,.33f, .66f, .34f,.84f, .88f, -1.8f),
            p ("Chromatic Steam",   0, .64f,  17, 1.58f,  16, .0f, .94f,.57f, .54f, .44f,1.0f, .94f, -2.0f),
            p ("Black Ice",         1, .90f, -23, 0.74f, -18, .0f, .24f,.025f,.72f, .58f,1.0f,.80f, -1.2f),
            p ("Total Dissolution", 0, .94f,  41, 1.92f,  22, .65f,1.0f,1.10f,1.0f, .90f,1.0f,.70f, -2.7f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    float SpectralMeltProcessor::protect (float sample) noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= 0.98f) return sample;
        return std::copysign (0.98f + 0.02f * (1.0f - std::exp (-(magnitude - 0.98f) * 4.0f)), sample);
    }

    float SpectralMeltProcessor::randomBipolar() noexcept
    {
        randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
        return (float) (randomState & 0x00ffffffu) / 8388608.0f - 1.0f;
    }

    void SpectralMeltProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = juce::jmax (8000.0, sampleRate);
        ringPosition = 0;
        samplesUntilFrame = hopSize;
        samplesReceived = 0;
        motionPhase = 0.0;
        randomState = 0x4d454c54u;
        wasFrozen = false;
        for (int sample = 0; sample < fftSize; ++sample)
            window[(size_t) sample] = 0.5f - 0.5f * std::cos (
                juce::MathConstants<float>::twoPi * (float) sample / (float) fftSize);
        for (auto& channel : channels) channel = {};
        mixSmooth.reset (sr, 0.025);
        outputSmooth.reset (sr, 0.025);
        mixSmooth.setCurrentAndTargetValue (mixParam->load());
        outputSmooth.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));
        setLatencySamples (fftSize);
        for (auto& band : uiSpectrum) band.store (0.0f, std::memory_order_relaxed);
        for (auto& band : uiSpectrumIn) band.store (0.0f, std::memory_order_relaxed);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void SpectralMeltProcessor::processFrame (int channelIndex, bool hasSidechain, bool freeze,
                                               float blur, float shift, float stretch, float formant,
                                               float cross, float smear, float feedback, float stereo,
                                               float motion)
    {
        auto& channel = channels[(size_t) channelIndex];
        fftData.fill (0.0f);
        sideFftData.fill (0.0f);
        for (int sample = 0; sample < fftSize; ++sample)
        {
            const int index = (ringPosition + sample) % fftSize;
            fftData[(size_t) sample] = channel.input[(size_t) index] * window[(size_t) sample];
            sideFftData[(size_t) sample] = channel.side[(size_t) index] * window[(size_t) sample];
        }
        fft.performRealOnlyForwardTransform (fftData.data());
        if (hasSidechain && cross > 0.0001f)
            fft.performRealOnlyForwardTransform (sideFftData.data());

        const bool canFreeze = freeze && samplesReceived >= fftSize;
        if (! canFreeze) channel.frozenValid = false;
        double sourceEnergy = 0.0;
        for (int bin = 0; bin < binCount; ++bin)
        {
            const int pair = bin * 2;
            const float real = fftData[(size_t) pair];
            const float imaginary = bin == fftSize / 2 ? 0.0f : fftData[(size_t) pair + 1];
            float magnitude = std::sqrt (real * real + imaginary * imaginary);
            float phase = std::atan2 (imaginary, real);
            if (hasSidechain && cross > 0.0001f)
            {
                const float sideReal = sideFftData[(size_t) pair];
                const float sideImaginary = bin == fftSize / 2 ? 0.0f : sideFftData[(size_t) pair + 1];
                const float sideMagnitude = std::sqrt (sideReal * sideReal + sideImaginary * sideImaginary);
                magnitude = std::pow (juce::jmax (1.0e-8f, magnitude), 1.0f - cross)
                    * std::pow (juce::jmax (1.0e-8f, sideMagnitude), cross);
            }
            const float blurAmount = blur * 0.985f;
            channel.historyMag[(size_t) bin] += (magnitude - channel.historyMag[(size_t) bin])
                * (1.0f - blurAmount);
            magnitude = channel.historyMag[(size_t) bin];
            if (canFreeze)
            {
                if (! channel.frozenValid)
                {
                    channel.frozenMag[(size_t) bin] = magnitude;
                    channel.frozenPhase[(size_t) bin] = phase;
                }
                magnitude = channel.frozenMag[(size_t) bin];
                phase = channel.frozenPhase[(size_t) bin];
                channel.frozenPhase[(size_t) bin] += juce::MathConstants<float>::twoPi
                    * (float) bin * (float) hopSize / (float) fftSize;
            }
            sourceMag[(size_t) bin] = magnitude;
            sourcePhase[(size_t) bin] = phase;
            sourceEnergy += (double) magnitude * magnitude;
        }
        channel.frozenValid = canFreeze;

        synthesis.fill (0.0f);
        double shapedEnergy = 0.0;
        const float formantRatio = std::pow (2.0f, (formant + motion * 8.0f) / 12.0f);
        const float stereoShift = channelIndex == 0 ? -stereo * 1.7f : stereo * 1.7f;
        for (int bin = 0; bin < binCount; ++bin)
        {
            const float sourceBin = ((float) bin - shift - stereoShift) / juce::jmax (0.50f, stretch);
            const int lower = (int) std::floor (sourceBin);
            float magnitude = 0.0f, phase = 0.0f;
            if (lower >= 0 && lower + 1 < binCount)
            {
                const float fraction = sourceBin - (float) lower;
                magnitude = juce::jmap (fraction, sourceMag[(size_t) lower], sourceMag[(size_t) lower + 1]);
                phase = juce::jmap (fraction, sourcePhase[(size_t) lower], sourcePhase[(size_t) lower + 1]);
            }
            const float frequency = (float) bin * (float) sr / (float) fftSize;
            const float shiftedFrequency = frequency / juce::jmax (0.25f, formantRatio);
            const auto gaussian = [] (float value, float centre, float width)
            {
                const float distance = (value - centre) / width;
                return std::exp (-0.5f * distance * distance);
            };
            const float vowel = 0.58f + 0.55f * gaussian (shiftedFrequency, 720.0f, 430.0f)
                + 0.42f * gaussian (shiftedFrequency, 2200.0f, 920.0f);
            magnitude *= vowel;
            magnitude = magnitude * (1.0f - feedback)
                + channel.feedbackMag[(size_t) bin] * feedback;
            channel.feedbackMag[(size_t) bin] = juce::jmin (magnitude, 24.0f * (float) fftSize);
            phase += randomBipolar() * smear * juce::MathConstants<float>::pi;
            shapedMag[(size_t) bin] = magnitude;
            shapedPhase[(size_t) bin] = phase;
            shapedEnergy += (double) magnitude * magnitude;
            const int pair = bin * 2;
            synthesis[(size_t) pair] = magnitude * std::cos (phase);
            if (bin != fftSize / 2) synthesis[(size_t) pair + 1] = magnitude * std::sin (phase);
        }
        const float energyMakeup = juce::jlimit (0.25f, 16.0f,
            (float) std::sqrt ((sourceEnergy + 1.0e-12) / (shapedEnergy + 1.0e-12)));
        for (auto& value : synthesis) value *= energyMakeup;
        fft.performRealOnlyInverseTransform (synthesis.data());
        for (int sample = 0; sample < fftSize; ++sample)
        {
            const int index = (ringPosition + sample) % fftSize;
            channel.output[(size_t) index] += synthesis[(size_t) sample]
                * window[(size_t) sample] * (2.0f / 3.0f);
        }

        if (channelIndex == 0)
            for (int band = 0; band < displayBands; ++band)
            {
                const float normalized = (float) band / (float) (displayBands - 1);
                const int bin = juce::jlimit (1, binCount - 1,
                    (int) std::round (std::pow (normalized, 2.15f) * (float) (binCount - 1)));
                // What is resynthesised: the shaped spectrum with its energy make-up.
                const float level = juce::jlimit (0.0f, 1.0f,
                    (juce::Decibels::gainToDecibels (shapedMag[(size_t) bin] * energyMakeup / (float) fftSize + 1.0e-8f) + 72.0f) / 66.0f);
                const float old = uiSpectrum[(size_t) band].load (std::memory_order_relaxed);
                uiSpectrum[(size_t) band].store (juce::jmax (level, old * 0.82f), std::memory_order_relaxed);
                // The same band of the sound coming in (fftData still holds its transform).
                const float inReal = fftData[(size_t) bin * 2];
                const float inImaginary = bin == fftSize / 2 ? 0.0f : fftData[(size_t) bin * 2 + 1];
                const float inLevel = juce::jlimit (0.0f, 1.0f,
                    (juce::Decibels::gainToDecibels (std::sqrt (inReal * inReal + inImaginary * inImaginary)
                                                     / (float) fftSize + 1.0e-8f) + 72.0f) / 66.0f);
                const float oldIn = uiSpectrumIn[(size_t) band].load (std::memory_order_relaxed);
                uiSpectrumIn[(size_t) band].store (juce::jmax (inLevel, oldIn * 0.82f), std::memory_order_relaxed);
            }
    }

    void SpectralMeltProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void SpectralMeltProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        juce::ignoreUnused (midi);
        auto main = getBusBuffer (buffer, false, 0);
        const int channelCount = juce::jmin (2, main.getNumChannels());
        if (channelCount == 0) return;
        const bool hasSidechain = getBusCount (true) > 1 && getBus (true, 1) != nullptr
            && getBus (true, 1)->isEnabled();
        auto sidechain = hasSidechain ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
        const bool frozen = freezeParam->load() > 0.5f;
        if (frozen != wasFrozen)
        {
            if (! frozen) for (auto& channel : channels) channel.frozenValid = false;
            wasFrozen = frozen;
        }
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));
        const float blur = blurParam->load(), shift = shiftParam->load(), stretch = stretchParam->load();
        const float formant = formantParam->load(), cross = crossParam->load();
        const float motionDepth = motionParam->load(), rate = rateParam->load();
        const float smear = smearParam->load(), feedback = feedbackParam->load(), stereo = stereoParam->load();
        float inputPeak = 0.0f, outputPeak = 0.0f, sidechainPeak = 0.0f;
        const bool sidechainFeeds = hasSidechain && sidechain.getNumChannels() > 0;

        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            std::array<float, 2> drySample {}, wetSample {};
            for (int channel = 0; channel < channelCount; ++channel)
            {
                auto& state = channels[(size_t) channel];
                const float input = main.getSample (channel, sample);
                inputPeak = juce::jmax (inputPeak, std::abs (input));
                drySample[(size_t) channel] = state.dry[(size_t) ringPosition];
                state.dry[(size_t) ringPosition] = input;
                state.input[(size_t) ringPosition] = input;
                state.side[(size_t) ringPosition] = hasSidechain && sidechain.getNumChannels() > 0
                    ? sidechain.getSample (juce::jmin (channel, sidechain.getNumChannels() - 1), sample) : input;
                if (sidechainFeeds)   // display only
                    sidechainPeak = juce::jmax (sidechainPeak, std::abs (state.side[(size_t) ringPosition]));
                wetSample[(size_t) channel] = state.output[(size_t) ringPosition];
                state.output[(size_t) ringPosition] = 0.0f;
            }
            if (channelCount == 1)
            {
                channels[1].input[(size_t) ringPosition] = channels[0].input[(size_t) ringPosition];
                channels[1].side[(size_t) ringPosition] = channels[0].side[(size_t) ringPosition];
            }
            ringPosition = (ringPosition + 1) % fftSize;
            samplesReceived = juce::jmin (fftSize, samplesReceived + 1);
            if (--samplesUntilFrame <= 0)
            {
                samplesUntilFrame = hopSize;
                motionPhase += juce::MathConstants<double>::twoPi * rate * (double) hopSize / sr;
                if (motionPhase >= juce::MathConstants<double>::twoPi)
                    motionPhase = std::fmod (motionPhase, juce::MathConstants<double>::twoPi);
                const float motion = std::sin ((float) motionPhase) * motionDepth;
                for (int channel = 0; channel < channelCount; ++channel)
                    processFrame (channel, hasSidechain, frozen, blur, shift, stretch, formant,
                                  cross, smear, feedback, stereo, motion);
            }
            const float mix = mixSmooth.getNextValue();
            const float output = outputSmooth.getNextValue();
            const float dryGain = std::sqrt (juce::jmax (0.0f, 1.0f - mix));
            const float wetGain = std::sqrt (juce::jmax (0.0f, mix));
            for (int channel = 0; channel < channelCount; ++channel)
            {
                const float result = protect ((drySample[(size_t) channel] * dryGain
                                               + wetSample[(size_t) channel] * wetGain) * output);
                main.setSample (channel, sample, result);
                outputPeak = juce::jmax (outputPeak, std::abs (result));
            }
        }
        uiInputLevel.store (juce::jmax (inputPeak, uiInputLevel.load() * 0.84f), std::memory_order_relaxed);
        uiOutputLevel.store (juce::jmax (outputPeak, uiOutputLevel.load() * 0.84f), std::memory_order_relaxed);
        uiFrozen.store (frozen, std::memory_order_relaxed);
        uiExternalSidechain.store (hasSidechain, std::memory_order_relaxed);
        // The sweep as it is applied: nothing when Formant Motion is 0.
        uiMotion.store ((float) std::sin (motionPhase) * motionDepth, std::memory_order_relaxed);
        uiSidechainLevel.store (juce::jmax (sidechainPeak, uiSidechainLevel.load (std::memory_order_relaxed) * 0.84f),
                                std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* SpectralMeltProcessor::createEditor() { return new SpectralMeltEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::SpectralMeltProcessor(); }
#endif
