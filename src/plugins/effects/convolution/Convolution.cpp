#include "Convolution.h"
#include "ConvolutionEditor.h"
#include "core/SampleIO.h"
#include "core/StarterContent.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    static const juce::Identifier kIrPath ("irPath");
    static constexpr double kMaxPreDelaySeconds = 0.25;

    APVTS::ParameterLayout ConvolutionProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        const auto decimal3 = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, 3); });
        const auto milliseconds = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, 1) + " ms"; });
        const auto frequency = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int)
            {
                return value >= 1000.0f ? String (value / 1000.0f, 1) + " kHz"
                                        : String (value, 0) + " Hz";
            });
        const auto decibels = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, 1) + " dB"; });
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f, decimal3));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "predelay", 1 }, "Pre-delay",
                   NormalisableRange<float> (0.0f, 200.0f, 0.1f), 0.0f, milliseconds));   // ms
        // Tone controls on the WET path. Every convolution mix needs them: real
        // IRs carry the room's own low end and top, and both usually fight the
        // source they were meant to sit behind.
        {
            NormalisableRange<float> hr (20.0f, 1000.0f);
            hr.setSkewForCentre (150.0f);
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "wethp", 1 }, "Wet Low Cut", hr, 20.0f, frequency));   // 20 = off
        }
        {
            NormalisableRange<float> lr (1000.0f, 20000.0f);
            lr.setSkewForCentre (6000.0f);
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "wetlp", 1 }, "Wet High Cut", lr, 20000.0f, frequency));   // 20k = off
        }
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, decibels));
        return l;
    }

    ConvolutionProcessor::ConvolutionProcessor()
        : PluginBase ("Dish Soap Convolution", layout(), false)
    {
        mixParam   = apvts.getRawParameterValue ("mix");
        preParam   = apvts.getRawParameterValue ("predelay");
        hpParam    = apvts.getRawParameterValue ("wethp");
        lpParam    = apvts.getRawParameterValue ("wetlp");
        levelParam = apvts.getRawParameterValue ("level");

        // A long IR keeps ringing after the last note; tell the host so an
        // export does not cut the tail off.
        tailSeconds = 10.0f;

        // Preserve the five original tone presets and append self-contained
        // generated spaces. Original tone presets still preserve a user's IR.
        factoryPresets = {
            { "Init",        { { "mix", 0.30f }, { "predelay", 0.0f },  { "wethp", 20.0f },  { "wetlp", 20000.0f }, { "level", 0.0f } } },
            { "Vocal Plate", { { "mix", 0.25f }, { "predelay", 20.0f }, { "wethp", 200.0f }, { "wetlp", 8000.0f },  { "level", 0.0f } } },
            { "Big Room",    { { "mix", 0.40f }, { "predelay", 35.0f }, { "wethp", 120.0f }, { "wetlp", 12000.0f }, { "level", -2.0f } } },
            { "Tight Amb",   { { "mix", 0.20f }, { "predelay", 0.0f },  { "wethp", 250.0f }, { "wetlp", 9000.0f },  { "level", 0.0f } } },
            { "Dark Hall",   { { "mix", 0.45f }, { "predelay", 50.0f }, { "wethp", 100.0f }, { "wetlp", 4500.0f },  { "level", -3.0f } } },
            { "Generated Small Room", { { "mix", .22f }, { "wethp", 100 }, { "wetlp", 11000 } }, "starter-ir:0" },
            { "Generated Bright Chamber", { { "mix", .26f }, { "predelay", 12 }, { "wethp", 150 }, { "wetlp", 14000 } }, "starter-ir:1" },
            { "Generated Soft Hall", { { "mix", .32f }, { "predelay", 24 }, { "wethp", 140 }, { "wetlp", 7500 } }, "starter-ir:2" },
            { "Generated Long Space", { { "mix", .38f }, { "predelay", 35 }, { "wethp", 180 }, { "wetlp", 6000 }, { "level", -2 } }, "starter-ir:3" },
        };
        loadGeneratedResponse (0);
    }

    void ConvolutionProcessor::loadGeneratedResponse (int index)
    {
        auto response = starter::response (index);
        if (installResponse (*response.buffer, response.sampleRate).wasOk())
        {
            apvts.state.removeProperty (kIrPath, nullptr);
            apvts.state.setProperty ("irName", response.name + " (built in)", nullptr);
        }
    }

    void ConvolutionProcessor::applyFactoryPresetExtraState (const juce::String& extra)
    {
        if (extra.startsWith ("starter-ir:"))
            loadGeneratedResponse (juce::jlimit (0, 3, extra.fromFirstOccurrenceOf (":", false, false).getIntValue()));
    }

    juce::String ConvolutionProcessor::currentIrName() const
    {
        const auto file = currentIrFile();
        return file == juce::File() ? apvts.state.getProperty ("irName", "Embedded impulse response").toString()
                                   : file.getFileName();
    }

    juce::AudioProcessorEditor* ConvolutionProcessor::createEditor()
    {
        return new ConvolutionEditor (*this);
    }

    juce::File ConvolutionProcessor::currentIrFile() const
    {
        return juce::File (apvts.state.getProperty (kIrPath).toString());
    }

    juce::Result ConvolutionProcessor::installResponse (juce::AudioBuffer<float> audio, double rate)
    {
        if (! std::isfinite (rate) || rate < 8000 || rate > 192000
            || audio.getNumChannels() < 1 || audio.getNumChannels() > 2
            || audio.getNumSamples() < 2 || audio.getNumSamples() / rate > 30.0)
            return juce::Result::fail ("Use a mono/stereo IR up to 30 seconds, at 8-192 kHz.");
        double energy = 0;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const float v = audio.getSample (ch, i);
                if (! std::isfinite (v)) return juce::Result::fail ("The IR contains invalid samples.");
                energy += (double) v * v;
            }
        if (energy < 1.0e-12) return juce::Result::fail ("The IR is silent.");
        juce::AudioBuffer<float> queued (audio);
        if (! irMailbox.submit (std::move (queued), rate,
            juce::dsp::Convolution::Trim::yes, juce::dsp::Convolution::Normalise::yes))
            return juce::Result::fail ("The IR queue is busy. Try again after playback processes a block.");
        savedIR = std::move (audio);
        irRate = rate;
        irTail.store (savedIR.getNumSamples() / rate + kMaxPreDelaySeconds, std::memory_order_relaxed);
        irLoaded.store (true, std::memory_order_release);
        return juce::Result::ok();
    }

    juce::Result ConvolutionProcessor::loadImpulseResponse (const juce::File& file)
    {
        if (file == juce::File())
        {
            if (savedIR.getNumSamples() > 0)
            {
                juce::AudioBuffer<float> identity (1, 1);
                identity.setSample (0, 0, 1.0f);
                if (! irMailbox.submit (std::move (identity), 48000))
                    return juce::Result::fail ("The IR queue is busy. Try again after playback processes a block.");
            }
            savedIR.setSize (0, 0);
            irLoaded.store (false, std::memory_order_release);
            irTail.store (0.0, std::memory_order_relaxed);
            apvts.state.removeProperty (kIrPath, nullptr);
            apvts.state.removeProperty ("irName", nullptr);
            return juce::Result::ok();
        }
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || ! validSampleDimensions (*reader)
            || reader->numChannels > 2 || reader->sampleRate < 8000 || reader->sampleRate > 192000
            || (double) reader->lengthInSamples / reader->sampleRate > 30.0)
            return juce::Result::fail ("Cannot read this IR. Use mono/stereo audio up to 30 seconds at 8-192 kHz.");
        juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
        if (! reader->read (&audio, 0, audio.getNumSamples(), 0, true, true))
            return juce::Result::fail ("Could not decode the complete impulse response.");
        const auto result = installResponse (std::move (audio), reader->sampleRate);
        if (result.wasOk())
        {
            apvts.state.setProperty (kIrPath, file.getFullPathName(), nullptr);
            apvts.state.removeProperty ("irName", nullptr);
        }
        return result;
    }

    void ConvolutionProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        auto xml = createParameterStateXml();
        if (xml == nullptr) return;
        if (savedIR.getNumSamples() > 0)
            xml->createNewChildElement ("ImpulseResponse")->addTextElement (encodeAudioBase64 (savedIR, irRate));
        copyXmlToBinary (*xml, destination);
    }

    void ConvolutionProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! isValidParameterStateXml (*xml)) return;
        if (auto* ir = xml->getChildByName ("ImpulseResponse"))
        {
            const auto encoded = ir->getAllSubText();
            if (encoded.length() > 64000000) return;
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            auto decoded = decodeAudioBase64 (formats, encoded, 30.0, 2, 192000.0);
            if (decoded.buffer == nullptr || installResponse (*decoded.buffer, decoded.sampleRate).failed()) return;
            xml->removeChildElement (ir, true);
        }
        else if (const juce::File file (xml->getStringAttribute (kIrPath.toString())); file.existsAsFile())
        {
            if (loadImpulseResponse (file).failed()) return;
        }
        else
        {
            if (savedIR.getNumSamples() > 0)
            {
                juce::AudioBuffer<float> identity (1, 1);
                identity.setSample (0, 0, 1.0f);
                if (! irMailbox.submit (std::move (identity), 48000)) return;
            }
            savedIR.setSize (0, 0);
            irLoaded.store (false, std::memory_order_release);
            irTail.store (0.0, std::memory_order_relaxed);
        }
        restoreParameterStateXml (*xml);
    }

    void ConvolutionProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        preparedBlock = juce::jmax (1, maxBlock);
        irMailbox.consume (conv);
        juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) preparedBlock, 2 };
        conv.prepare (spec);
        conv.reset();
        wetMix.reset (sr, .03);
        wetMix.setCurrentAndTargetValue (hasImpulseResponse() ? mixParam->load() : 0.0f);

        const int maxPre = (int) (kMaxPreDelaySeconds * sampleRate) + 1;
        for (auto& d : preDelay) { d.prepare (maxPre); d.reset(); }
        for (int ch = 0; ch < 2; ++ch) { wetHP[ch].reset(); wetLP[ch].reset(); }
        lastHp = lastLp = -1.0f;

        wet.setSize (2, preparedBlock);
        prepared = true;
    }

    void ConvolutionProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        if (! prepared || buffer.getNumChannels() == 0) return;
        for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
            for (int n = 0; n < buffer.getNumSamples(); ++n)
            {
                const float value = buffer.getSample (ch, n);
                buffer.setSample (ch, n, std::isfinite (value) ? juce::jlimit (-64.0f, 64.0f, value) : 0.0f);
            }
        irMailbox.consume (conv);
        for (int offset = 0; offset < buffer.getNumSamples(); offset += preparedBlock)
        {
            juce::AudioBuffer<float> chunk (buffer.getArrayOfWritePointers(),
                juce::jmin (2, buffer.getNumChannels()), offset,
                juce::jmin (preparedBlock, buffer.getNumSamples() - offset));
            processChunk (chunk);
        }
    }

    void ConvolutionProcessor::processChunk (juce::AudioBuffer<float>& buffer)
    {
        juce::ScopedNoDenormals noDenormals;

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (2, buffer.getNumChannels());
        if (numSamples <= 0 || numChannels <= 0)
            return;

        const float preMs = juce::jlimit (0.0f, 200.0f, preParam->load());
        const float outG  = juce::Decibels::decibelsToGain (levelParam->load());
        const float preSamples = preMs * 0.001f * (float) sr;

        // Wet copy, pre-delayed. Pre-delay before the convolution so the whole
        // response moves, rather than only its start.
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* src = buffer.getReadPointer (juce::jmin (ch, numChannels - 1));
            float* dst = wet.getWritePointer (ch);
            auto& line = preDelay[(size_t) ch];
            for (int i = 0; i < numSamples; ++i)
            {
                line.write (src[i]);
                dst[i] = preSamples < 1.0f ? src[i] : line.read (preSamples);
            }
        }

        {
            auto block = juce::dsp::AudioBlock<float> (wet).getSubBlock (0, (size_t) numSamples);
            juce::dsp::ProcessContextReplacing<float> ctx (block);
            conv.process (ctx);
        }

        // Wet tone. Coefficients only when the controls move.
        const float hpF = hpParam->load(), lpF = lpParam->load();
        const bool hpOn = hpF > 20.5f, lpOn = lpF < 19900.0f;
        if (hpOn && std::abs (hpF - lastHp) > 0.5f)
        {
            for (int ch = 0; ch < 2; ++ch) wetHP[ch].makeHighpass (sr, hpF, 0.707f);
            lastHp = hpF;
        }
        if (lpOn && std::abs (lpF - lastLp) > 0.5f)
        {
            for (int ch = 0; ch < 2; ++ch) wetLP[ch].makeLowpass (sr, lpF, 0.707f);
            lastLp = lpF;
        }

        wetMix.setTargetValue (hasImpulseResponse()
            ? juce::jlimit (0.0f, 1.0f, mixParam->load()) : 0.0f);
        for (int i = 0; i < numSamples; ++i)
        {
            const float mix = wetMix.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float v = wet.getSample (ch, i);
                if (hpOn) v = wetHP[ch].process (v);
                if (lpOn) v = wetLP[ch].process (v);
                buffer.setSample (ch, i, buffer.getSample (ch, i) * (1.0f - mix) + v * mix * outG);
            }
        }
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ConvolutionProcessor();
}
#endif
