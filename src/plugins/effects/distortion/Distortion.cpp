#include "Distortion.h"
#include "DistortionEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout DistortionProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "drive", 1 }, "Drive",
                   NormalisableRange<float> (0.0f, 36.0f, 0.1f), 6.0f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "type", 1 }, "Type",
                   StringArray { "Soft", "Hard", "Fold", "Sine" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "bias", 1 }, "Bias",
                   NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));      // asymmetry
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));       // dark <-> bright tilt
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f));
        return l;
    }

    DistortionProcessor::DistortionProcessor()
        : PluginBase ("Dish Soap Distortion", layout(), false)
    {
        driveParam = apvts.getRawParameterValue ("drive");
        mixParam   = apvts.getRawParameterValue ("mix");
        levelParam = apvts.getRawParameterValue ("level");
        typeParam  = apvts.getRawParameterValue ("type");
        biasParam  = apvts.getRawParameterValue ("bias");
        toneParam  = apvts.getRawParameterValue ("tone");

        factoryPresets = {
            { "Warm Drive",  { { "drive", 10.0f }, { "type", 0.0f }, { "bias", 0.20f }, { "tone", 0.50f }, { "mix", 1.0f }, { "level", -1.0f } } },
            { "Crunch",      { { "drive", 18.0f }, { "type", 0.0f }, { "bias", 0.30f }, { "tone", 0.58f }, { "mix", 1.0f }, { "level", -3.0f } } },
            { "Fuzz Wall",   { { "drive", 30.0f }, { "type", 1.0f }, { "bias", 0.05f }, { "tone", 0.62f }, { "mix", 1.0f }, { "level", -6.0f } } },
            { "Octave Fold", { { "drive", 16.0f }, { "type", 2.0f }, { "bias", 0.00f }, { "tone", 0.45f }, { "mix", 0.8f }, { "level", -3.0f } } },
            { "Sine Shaper", { { "drive",  8.0f }, { "type", 3.0f }, { "bias", 0.15f }, { "tone", 0.50f }, { "mix", 1.0f }, { "level", -2.0f } } },
            { "Parallel Grit", { { "drive", 24.0f }, { "type", 1.0f }, { "bias", 0.10f }, { "tone", 0.55f }, { "mix", 0.45f }, { "level", -1.0f } } },
            { "Init",        { { "drive", 6.0f },  { "type", 0.0f }, { "bias", 0.00f }, { "tone", 0.50f }, { "mix", 1.0f },  { "level", 0.0f } } },
            // -- Subtle colour --
            { "Tape Saturate",{ { "drive", 5.0f }, { "type", 0.0f }, { "bias", 0.10f }, { "tone", 0.45f }, { "mix", 1.0f },  { "level", 0.0f } } },
            { "Console Push",{ { "drive", 8.0f },  { "type", 3.0f }, { "bias", 0.05f }, { "tone", 0.52f }, { "mix", 1.0f },  { "level", -1.0f } } },
            { "Bass Growl",  { { "drive", 14.0f }, { "type", 0.0f }, { "bias", 0.25f }, { "tone", 0.35f }, { "mix", 0.7f },  { "level", -2.0f } } },
            // -- Guitar / heavy --
            { "Overdrive",   { { "drive", 22.0f }, { "type", 0.0f }, { "bias", 0.35f }, { "tone", 0.60f }, { "mix", 1.0f },  { "level", -4.0f } } },
            { "Metal Gain",  { { "drive", 34.0f }, { "type", 1.0f }, { "bias", 0.15f }, { "tone", 0.68f }, { "mix", 1.0f },  { "level", -8.0f } } },
            { "Velcro Fuzz", { { "drive", 36.0f }, { "type", 1.0f }, { "bias", 0.45f }, { "tone", 0.55f }, { "mix", 1.0f },  { "level", -9.0f } } },
            // -- Effect --
            { "Ring Fold",   { { "drive", 28.0f }, { "type", 2.0f }, { "bias", 0.20f }, { "tone", 0.50f }, { "mix", 0.9f },  { "level", -6.0f } } },
            { "Drum Crunch", { { "drive", 16.0f }, { "type", 3.0f }, { "bias", 0.10f }, { "tone", 0.58f }, { "mix", 0.6f },  { "level", -2.0f } } },
        };
    }

    juce::AudioProcessorEditor* DistortionProcessor::createEditor() { return new DistortionEditor (*this); }

    void DistortionProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        baseSr = sampleRate;
        const auto numCh = (size_t) juce::jmax (1, getTotalNumInputChannels());
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            numCh, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple);   // 4×
        oversampler->initProcessing ((size_t) juce::jmax (1, maxBlock));
        oversampler->reset();
        setLatencySamples ((int) std::round (oversampler->getLatencyInSamples()));
        osSr = sampleRate * (double) oversampler->getOversamplingFactor();

        for (int ch = 0; ch < 2; ++ch)
        {
            dcBlock[ch].makeHighpass (osSr, 18.0f, 0.707f);
            dcBlock[ch].reset(); toneLo[ch].reset(); toneHi[ch].reset();
        }
        lastTone = -1.0f;

        drive.reset (osSr, 0.01); drive.setCurrentAndTargetValue (driveParam->load());
        mix.reset   (osSr, 0.01); mix.setCurrentAndTargetValue   (mixParam->load());
        level.reset (osSr, 0.01); level.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        bias.reset  (osSr, 0.01); bias.setCurrentAndTargetValue  (biasParam->load());
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void DistortionProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        sanitiseAudioInput (buffer);
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void DistortionProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        if (oversampler == nullptr) return;

        drive.setTargetValue (juce::Decibels::decibelsToGain (driveParam->load()));
        mix.setTargetValue   (mixParam->load());
        level.setTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        bias.setTargetValue  (biasParam->load());
        const auto type = (dsp::ShaperType) (int) typeParam->load();

        const float toneV = toneParam->load();
        if (std::abs (toneV - lastTone) > 1.0e-4f)
        {
            const float tilt = (toneV - 0.5f) * 2.0f * 9.0f;   // ±9 dB
            for (int ch = 0; ch < 2; ++ch)
            {
                toneLo[ch].makeLowShelf  (osSr, 700.0f,  -tilt);
                toneHi[ch].makeHighShelf (osSr, 2000.0f,  tilt);
            }
            lastTone = toneV;
        }

        const int numSamples = buffer.getNumSamples();
        float inPk = 0.0f;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            inPk = juce::jmax (inPk, buffer.getMagnitude (ch, 0, numSamples));

        juce::dsp::AudioBlock<float> block (buffer);
        auto os = oversampler->processSamplesUp (block);

        const int osNum = (int) os.getNumSamples();
        const int numCh = (int) juce::jmin ((size_t) 2, os.getNumChannels());
        float* chans[2] = { numCh > 0 ? os.getChannelPointer (0) : nullptr,
                            numCh > 1 ? os.getChannelPointer (1) : nullptr };

        for (int n = 0; n < osNum; ++n)
        {
            const float d  = drive.getNextValue();
            const float m  = mix.getNextValue();
            const float lv = level.getNextValue();
            const float b  = bias.getNextValue() * 0.7f;
            // The curve's output at zero input is a constant offset. Take it
            // off here so silence stays exactly silent: left to the DC filter,
            // it came back as a thump after every reset and never fully settled.
            const float restingOffset = dsp::shape (b, type);

            for (int ch = 0; ch < numCh; ++ch)
            {
                const auto i = (size_t) ch;
                const float x   = chans[ch][n];
                float wet = dsp::shape (x * d + b, type) - restingOffset;
                wet = dcBlock[i].process (wet);                 // strip the DC the signal's asymmetry adds
                float y = x * (1.0f - m) + wet * m;             // parallel mix (same OS latency → phase-correct)
                y = toneLo[i].process (y);
                y = toneHi[i].process (y);
                chans[ch][n] = y * lv;
            }
        }

        oversampler->processSamplesDown (block);

        float outPk = 0.0f;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            outPk = juce::jmax (outPk, buffer.getMagnitude (ch, 0, numSamples));
        uiInPeak.store  (inPk,  std::memory_order_relaxed);
        uiOutPeak.store (outPk, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DistortionProcessor();
}
#endif
