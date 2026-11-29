#include "Harmonizer.h"
#include "HarmonizerEditor.h"
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    juce::String HarmonizerProcessor::voiceId (int voice, const char* suffix)
    {
        return "v" + juce::String (voice + 1) + "_" + suffix;
    }

    APVTS::ParameterLayout HarmonizerProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        constexpr int intervals[numVoices] { 3, 7, -12, 12 };
        constexpr float levels[numVoices] { -6.0f, -9.0f, -12.0f, -12.0f };
        constexpr float pans[numVoices] { -0.35f, 0.35f, -0.65f, 0.65f };
        for (int v = 0; v < numVoices; ++v)
        {
            const auto prefix = "Voice " + String (v + 1) + " ";
            l.add (std::make_unique<AudioParameterBool> (
                ParameterID { voiceId (v, "on"), 1 }, prefix + "On", v < 2));
            l.add (std::make_unique<AudioParameterInt> (
                ParameterID { voiceId (v, "interval"), 1 }, prefix + "Interval",
                -24, 24, intervals[v]));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { voiceId (v, "level"), 1 }, prefix + "Level",
                NormalisableRange<float> (-60.0f, 0.0f, 0.1f), levels[v]));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { voiceId (v, "pan"), 1 }, prefix + "Pan",
                NormalisableRange<float> (-1.0f, 1.0f, 0.001f), pans[v]));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { voiceId (v, "formant"), 1 }, prefix + "Formant",
                NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { voiceId (v, "delay"), 1 }, prefix + "Delay",
                NormalisableRange<float> (0.0f, 60.0f, 0.1f), 5.0f * (float) v));
        }
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "dry", 1 }, "Dry Level",
            NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -3.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "humanize", 1 }, "Humanize",
            NormalisableRange<float> (0.0f, 25.0f, 0.1f), 5.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "width", 1 }, "Width",
            NormalisableRange<float> (0.0f, 2.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "low", 1 }, "Low Cut",
            NormalisableRange<float> (20.0f, 1000.0f, 1.0f, 0.35f), 60.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "high", 1 }, "High Cut",
            NormalisableRange<float> (3000.0f, 20000.0f, 1.0f, 0.4f), 16000.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));
        return l;
    }

    HarmonizerProcessor::HarmonizerProcessor()
        : PluginBase ("Dish Soap Harmonizer", layout(), false)
    {
        for (int v = 0; v < numVoices; ++v)
        {
            onP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "on"));
            intervalP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "interval"));
            levelP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "level"));
            panP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "pan"));
            formantP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "formant"));
            delayP[(size_t) v] = apvts.getRawParameterValue (voiceId (v, "delay"));
        }
        dryP = apvts.getRawParameterValue ("dry");
        humanizeP = apvts.getRawParameterValue ("humanize");
        widthP = apvts.getRawParameterValue ("width");
        lowP = apvts.getRawParameterValue ("low");
        highP = apvts.getRawParameterValue ("high");
        outputP = apvts.getRawParameterValue ("output");

        factoryPresets = {
            { "Pop Thirds", { { "v1_interval", 4 }, { "v1_level", -7 }, { "v1_pan", -0.25f }, { "v2_interval", 7 }, { "v2_level", -10 }, { "v2_pan", 0.3f }, { "humanize", 7 }, { "dry", -2 } } },
            { "Minor Stack", { { "v1_interval", 3 }, { "v1_level", -6 }, { "v2_interval", 7 }, { "v2_level", -9 }, { "v3_on", 1 }, { "v3_interval", 10 }, { "v3_level", -13 }, { "width", 1.25f } } },
            { "Major Stack", { { "v1_interval", 4 }, { "v1_level", -6 }, { "v2_interval", 7 }, { "v2_level", -9 }, { "v3_on", 1 }, { "v3_interval", 12 }, { "v3_level", -13 }, { "width", 1.25f } } },
            { "Octave Doubler", { { "v1_interval", -12 }, { "v1_level", -7 }, { "v1_pan", -0.15f }, { "v2_interval", 12 }, { "v2_level", -10 }, { "v2_pan", 0.15f }, { "humanize", 3 }, { "dry", -1 } } },
            { "Wide Fifths", { { "v1_interval", -7 }, { "v1_level", -8 }, { "v1_pan", -0.8f }, { "v2_interval", 7 }, { "v2_level", -8 }, { "v2_pan", 0.8f }, { "width", 1.6f }, { "humanize", 9 } } },
            { "Vocal Trio", { { "v1_interval", 3 }, { "v1_level", -7 }, { "v1_formant", -1.5f }, { "v1_delay", 11 }, { "v2_interval", 7 }, { "v2_level", -9 }, { "v2_formant", 1.2f }, { "v2_delay", 19 }, { "humanize", 11 }, { "high", 13000 } } },
            { "Deep Double", { { "v1_interval", -12 }, { "v1_level", -4 }, { "v1_formant", -3 }, { "v2_on", 0 }, { "dry", -4 }, { "low", 45 }, { "high", 11000 } } },
            { "Air Choir", { { "v1_interval", 7 }, { "v1_level", -8 }, { "v1_formant", 2 }, { "v2_interval", 12 }, { "v2_level", -9 }, { "v2_formant", 3 }, { "v3_on", 1 }, { "v3_interval", 19 }, { "v3_level", -15 }, { "v3_formant", 4 }, { "width", 1.5f }, { "high", 18000 } } },
            { "Four Voice Wall", { { "v1_interval", -12 }, { "v1_level", -10 }, { "v2_interval", -5 }, { "v2_level", -9 }, { "v3_on", 1 }, { "v3_interval", 7 }, { "v3_level", -9 }, { "v4_on", 1 }, { "v4_interval", 12 }, { "v4_level", -10 }, { "width", 1.45f }, { "humanize", 14 }, { "dry", -5 } } },
            { "Formant Creatures", { { "v1_interval", -5 }, { "v1_level", -6 }, { "v1_formant", -8 }, { "v2_interval", 5 }, { "v2_level", -7 }, { "v2_formant", 8 }, { "humanize", 4 }, { "dry", -9 } } },
            { "Parallel Subtle", { { "v1_interval", 3 }, { "v1_level", -16 }, { "v2_interval", -3 }, { "v2_level", -18 }, { "humanize", 8 }, { "dry", 0 } } },
            { "Init", {} }
        };
    }

    void HarmonizerProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        preparedBlock = juce::jmax (1, maxBlock);
        inputScratch.setSize (2, preparedBlock, false, false, true);
        const int voiceDelaySize = (int) std::ceil (0.09 * sr) + preparedBlock + 4;
        // Each voice's shifter does its transform once per interval. Prepared
        // alike, all four did it in the same host block, which then took four
        // times as long as it need; staggered, they take turns.
        int voiceIndex = 0;
        for (auto& voice : voices)
        {
            voice.shifter.prepareStaggered (sampleRate, 2, (double) voiceIndex++ / (double) numVoices);
            voice.shifted.setSize (2, preparedBlock, false, false, true);
            for (auto& channel : voice.delay) channel.assign ((size_t) voiceDelaySize, 0.0f);
            voice.write = 0;
            voice.gain.reset (sampleRate, 0.025);
            voice.gain.setCurrentAndTargetValue (0.0f);
        }
        latency = voices[0].shifter.latencySamples();
        setLatencySamples (latency);
        uiLatency.store (latency, std::memory_order_relaxed);
        const int drySize = latency + preparedBlock + 4;
        for (auto& channel : dryDelay) channel.assign ((size_t) drySize, 0.0f);
        dryWrite = 0;
        dryGain.reset (sampleRate, 0.025); outputGain.reset (sampleRate, 0.025);
        widthSmooth.reset (sampleRate, 0.025);
        dryGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (dryP->load(), -60.0f));
        outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputP->load()));
        widthSmooth.setCurrentAndTargetValue (widthP->load());
        lastLow = lastHigh = -1.0f;
        for (auto& v : scopeIn) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeOut) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : uiVoiceLevel) v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
        tailSeconds = (float) latency / (float) sampleRate + 0.09f;
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void HarmonizerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        sanitiseAudioInput (buffer);
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void HarmonizerProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        const int samples = buffer.getNumSamples();
        if (samples <= 0 || samples > preparedBlock || buffer.getNumChannels() <= 0) return;

        for (int n = 0; n < samples; ++n)
        {
            const float l = buffer.getSample (0, n);
            const float r = buffer.getNumChannels() > 1 ? buffer.getSample (1, n) : l;
            inputScratch.setSample (0, n, l); inputScratch.setSample (1, n, r);
        }
        const float* input[] { inputScratch.getReadPointer (0), inputScratch.getReadPointer (1) };
        constexpr float detuneSigns[numVoices] { -1.0f, 0.7f, -0.45f, 1.0f };
        const float humanize = humanizeP->load();
        for (int v = 0; v < numVoices; ++v)
        {
            auto& voice = voices[(size_t) v];
            voice.shifter.setPitchSemitones (intervalP[(size_t) v]->load()
                + detuneSigns[v] * humanize * 0.01f);
            voice.shifter.setFormantSemitones (formantP[(size_t) v]->load());
            float* output[] { voice.shifted.getWritePointer (0), voice.shifted.getWritePointer (1) };
            voice.shifter.process (input, output, samples);
            const float target = onP[(size_t) v]->load() > 0.5f
                ? juce::Decibels::decibelsToGain (levelP[(size_t) v]->load(), -60.0f) : 0.0f;
            voice.gain.setTargetValue (target);
        }

        dryGain.setTargetValue (juce::Decibels::decibelsToGain (dryP->load(), -60.0f));
        outputGain.setTargetValue (juce::Decibels::decibelsToGain (outputP->load()));
        widthSmooth.setTargetValue (widthP->load());
        const float low = lowP->load(), high = highP->load();
        if (std::abs (low - lastLow) > 0.5f || std::abs (high - lastHigh) > 0.5f)
        {
            for (auto& f : outputHp) f.makeHighpass (sr, low, 0.707f);
            for (auto& f : outputLp) f.makeLowpass (sr, high, 0.707f);
            lastLow = low; lastHigh = high;
        }

        std::array<float, numVoices> peaks {};
        std::array<int, numVoices> voiceDelaySamples {};
        std::array<float, numVoices> panLeft {}, panRight {};
        for (int v = 0; v < numVoices; ++v)
        {
            const float extraMs = delayP[(size_t) v]->load() + humanize * 0.12f * (float) v;
            voiceDelaySamples[(size_t) v] = juce::jlimit (
                0, (int) voices[(size_t) v].delay[0].size() - 1,
                (int) std::lround (extraMs * 0.001f * (float) sr));
            const float pan = panP[(size_t) v]->load();
            panLeft[(size_t) v] = std::sqrt (juce::jmax (0.0f, 1.0f - pan));
            panRight[(size_t) v] = std::sqrt (juce::jmax (0.0f, 1.0f + pan));
        }
        int scope = scopeWrite.load (std::memory_order_relaxed);
        for (int n = 0; n < samples; ++n)
        {
            const float inL = inputScratch.getSample (0, n), inR = inputScratch.getSample (1, n);
            for (int ch = 0; ch < 2; ++ch)
                dryDelay[(size_t) ch][(size_t) dryWrite] = ch == 0 ? inL : inR;
            int dryRead = dryWrite - latency;
            if (dryRead < 0) dryRead += (int) dryDelay[0].size();
            const float delayedDryL = dryDelay[0][(size_t) dryRead];
            const float delayedDryR = dryDelay[1][(size_t) dryRead];
            if (++dryWrite >= (int) dryDelay[0].size()) dryWrite = 0;

            float wetL = 0.0f, wetR = 0.0f;
            for (int v = 0; v < numVoices; ++v)
            {
                auto& voice = voices[(size_t) v];
                voice.delay[0][(size_t) voice.write] = voice.shifted.getSample (0, n);
                voice.delay[1][(size_t) voice.write] = voice.shifted.getSample (1, n);
                int read = voice.write - voiceDelaySamples[(size_t) v];
                if (read < 0) read += (int) voice.delay[0].size();
                const float gain = voice.gain.getNextValue();
                const float vl = voice.delay[0][(size_t) read] * gain * panLeft[(size_t) v];
                const float vr = voice.delay[1][(size_t) read] * gain * panRight[(size_t) v];
                wetL += vl; wetR += vr;
                peaks[(size_t) v] = juce::jmax (peaks[(size_t) v], std::max (std::abs (vl), std::abs (vr)));
                if (++voice.write >= (int) voice.delay[0].size()) voice.write = 0;
            }

            const float width = widthSmooth.getNextValue();
            const float mid = 0.5f * (wetL + wetR), side = 0.5f * (wetL - wetR) * width;
            wetL = outputLp[0].process (outputHp[0].process (mid + side));
            wetR = outputLp[1].process (outputHp[1].process (mid - side));
            const float dry = dryGain.getNextValue(), out = outputGain.getNextValue();
            const float outL = (delayedDryL * dry + wetL) * out;
            const float outR = (delayedDryR * dry + wetR) * out;
            if (buffer.getNumChannels() > 1)
            {
                buffer.setSample (0, n, outL); buffer.setSample (1, n, outR);
            }
            else
                buffer.setSample (0, n, 0.5f * (outL + outR));
            scopeIn[(size_t) scope].store (0.5f * (delayedDryL + delayedDryR), std::memory_order_relaxed);
            scopeOut[(size_t) scope].store (0.5f * (outL + outR), std::memory_order_relaxed);
            scope = (scope + 1) % scopeN;
        }
        scopeWrite.store (scope, std::memory_order_release);
        for (int v = 0; v < numVoices; ++v)
            uiVoiceLevel[(size_t) v].store (peaks[(size_t) v], std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* HarmonizerProcessor::createEditor()
    {
        return new HarmonizerEditor (*this);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::HarmonizerProcessor();
}
#endif
