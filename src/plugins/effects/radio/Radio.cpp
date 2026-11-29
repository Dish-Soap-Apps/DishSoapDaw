#include "Radio.h"
#include "RadioEditor.h"
#include <tuple>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout RadioProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "model", 1 }, "Model",
            StringArray { "AM", "FM", "CB", "Walkie-Talkie", "Shortwave", "Intercom", "Custom" }, 1));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "low", 1 }, "Low Cut",
            NormalisableRange<float> (20.0f, 2200.0f, 1.0f, 0.35f), 80.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "high", 1 }, "High Cut",
            NormalisableRange<float> (1000.0f, 20000.0f, 1.0f, 0.35f), 15000.0f));
        for (const auto& spec : std::array<std::tuple<const char*, const char*, float>, 8> {{
            { "drive", "Drive", 0.15f }, { "comp", "Compression", 0.35f },
            { "noise", "Noise", 0.03f }, { "static", "Static", 0.02f },
            { "hum", "Hum", 0.0f }, { "flutter", "Flutter", 0.05f },
            { "distance", "Distance", 0.0f }, { "squelch", "Squelch", 0.0f }
        }})
            l.add (std::make_unique<AudioParameterFloat> (
                ParameterID { std::get<0> (spec), 1 }, std::get<1> (spec),
                NormalisableRange<float> (0.0f, 1.0f, 0.001f), std::get<2> (spec)));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "tuning", 1 }, "Tuning",
            NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));
        return l;
    }

    RadioProcessor::RadioProcessor()
        : PluginBase ("Dish Soap Radio", layout(), false)
    {
        modelParam = apvts.getRawParameterValue ("model");
        lowParam = apvts.getRawParameterValue ("low");
        highParam = apvts.getRawParameterValue ("high");
        driveParam = apvts.getRawParameterValue ("drive");
        compParam = apvts.getRawParameterValue ("comp");
        noiseParam = apvts.getRawParameterValue ("noise");
        staticParam = apvts.getRawParameterValue ("static");
        humParam = apvts.getRawParameterValue ("hum");
        flutterParam = apvts.getRawParameterValue ("flutter");
        tuningParam = apvts.getRawParameterValue ("tuning");
        distanceParam = apvts.getRawParameterValue ("distance");
        squelchParam = apvts.getRawParameterValue ("squelch");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");

        factoryPresets = {
            { "Clean FM",       { { "model", 1 }, { "low", 60 }, { "high", 15500 }, { "drive", 0.000f }, { "comp", 0.025f }, { "noise", 0.015f }, { "static", 0.0f }, { "mix", 1.0f } } },
            { "AM Music",       { { "model", 0 }, { "low", 100 }, { "high", 5200 }, { "drive", 0.049f }, { "comp", 0.055f }, { "noise", 0.08f }, { "static", 0.04f }, { "hum", 0.05f }, { "flutter", 0.14f }, { "distance", 0.10f }, { "mix", 1.0f } } },
            { "CB Cab",         { { "model", 2 }, { "low", 280 }, { "high", 3400 }, { "drive", 0.108f }, { "comp", 0.214f }, { "noise", 0.10f }, { "static", 0.14f }, { "squelch", 0.30f }, { "mix", 1.0f }, { "output", -3.0f } } },
            { "Walkie Talkie",  { { "model", 3 }, { "low", 380 }, { "high", 2900 }, { "drive", 0.192f }, { "comp", 0.444f }, { "noise", 0.14f }, { "static", 0.20f }, { "squelch", 0.42f }, { "distance", 0.18f }, { "mix", 1.0f }, { "output", -2.0f } } },
            { "Shortwave Fade", { { "model", 4 }, { "low", 140 }, { "high", 4200 }, { "drive", 0.053f }, { "comp", 0.095f }, { "noise", 0.16f }, { "static", 0.25f }, { "hum", 0.08f }, { "flutter", 0.58f }, { "tuning", 0.22f }, { "distance", 0.42f }, { "mix", 1.0f } } },
            { "Numbers Station",{ { "model", 4 }, { "low", 220 }, { "high", 3300 }, { "drive", 0.145f }, { "comp", 0.381f }, { "noise", 0.13f }, { "static", 0.18f }, { "flutter", 0.32f }, { "tuning", -0.14f }, { "distance", 0.34f }, { "mix", 1.0f } } },
            { "Police Scanner", { { "model", 2 }, { "low", 320 }, { "high", 4200 }, { "drive", 0.000f }, { "comp", 0.357f }, { "noise", 0.08f }, { "static", 0.12f }, { "squelch", 0.62f }, { "mix", 1.0f } } },
            { "Broken Tuner",   { { "model", 0 }, { "low", 180 }, { "high", 4800 }, { "drive", 0.268f }, { "comp", 0.182f }, { "noise", 0.22f }, { "static", 0.40f }, { "hum", 0.12f }, { "flutter", 0.72f }, { "tuning", 0.68f }, { "distance", 0.60f }, { "mix", 1.0f }, { "output", -3.0f } } },
            { "Vintage Broadcast", { { "model", 0 }, { "low", 90 }, { "high", 6800 }, { "drive", 0.000f }, { "comp", 0.345f }, { "noise", 0.035f }, { "static", 0.01f }, { "hum", 0.03f }, { "flutter", 0.08f }, { "mix", 1.0f } } },
            { "Intercom",       { { "model", 5 }, { "low", 420 }, { "high", 3600 }, { "drive", 0.167f }, { "comp", 0.280f }, { "noise", 0.06f }, { "static", 0.03f }, { "mix", 1.0f } } },
            { "Distant Signal", { { "model", 1 }, { "low", 120 }, { "high", 9000 }, { "drive", 0.085f }, { "comp", 0.275f }, { "noise", 0.24f }, { "static", 0.26f }, { "flutter", 0.42f }, { "tuning", 0.18f }, { "distance", 0.78f }, { "mix", 1.0f } } },
            { "Parallel Radio", { { "model", 3 }, { "low", 350 }, { "high", 3200 }, { "drive", 0.000f }, { "comp", 0.000f }, { "noise", 0.08f }, { "static", 0.10f }, { "mix", 0.38f } } },
            { "Init",            { { "model", 6 }, { "low", 20 }, { "high", 20000 }, { "drive", 0.000f }, { "comp", 0.000f }, { "noise", 0.0f }, { "static", 0.0f }, { "hum", 0.0f }, { "flutter", 0.0f }, { "distance", 0.0f }, { "squelch", 0.0f }, { "mix", 1.0f } } },
        };
    }

    void RadioProcessor::prepareToPlay (double sampleRate, int)
    {
        radio.prepare (sampleRate);
        mixSmooth.reset (sampleRate, 0.02);
        outputSmooth.reset (sampleRate, 0.02);
        mixSmooth.setCurrentAndTargetValue (mixParam->load());
        outputSmooth.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (outputParam->load()));
        for (auto& v : scopeIn) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeOut) v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
    }

    void RadioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;
        const int channels = juce::jmin (2, buffer.getNumChannels());
        if (channels <= 0) return;

        dsp::RadioParams p;
        p.model = static_cast<dsp::RadioModel> (juce::jlimit (0, 6, (int) modelParam->load()));
        p.lowCutHz = lowParam->load();
        p.highCutHz = highParam->load();
        p.drive = driveParam->load();
        p.compression = compParam->load();
        p.noise = noiseParam->load();
        p.staticAmount = staticParam->load();
        p.hum = humParam->load();
        p.flutter = flutterParam->load();
        p.tuning = tuningParam->load();
        p.distance = distanceParam->load();
        p.squelch = squelchParam->load();
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        int w = scopeWrite.load (std::memory_order_relaxed);
        dsp::RadioFrame last;
        for (int n = 0; n < buffer.getNumSamples(); ++n)
        {
            const float inL = buffer.getSample (0, n);
            const float inR = channels > 1 ? buffer.getSample (1, n) : inL;
            const auto wet = radio.process (inL, inR, p);
            const float mix = mixSmooth.getNextValue();
            const float gain = outputSmooth.getNextValue();
            const float outL = (inL + (wet.left - inL) * mix) * gain;
            const float outR = (inR + (wet.right - inR) * mix) * gain;
            buffer.setSample (0, n, outL);
            if (channels > 1) buffer.setSample (1, n, outR);
            scopeIn[(size_t) w].store (inL, std::memory_order_relaxed);
            scopeOut[(size_t) w].store (outL, std::memory_order_relaxed);
            w = (w + 1) % scopeN;
            last = wet;
        }
        scopeWrite.store (w, std::memory_order_release);
        uiSignal.store (last.signalStrength, std::memory_order_relaxed);
        uiCarrier.store (last.carrier, std::memory_order_relaxed);
        uiSquelched.store (last.squelched, std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* RadioProcessor::createEditor()
    {
        return new RadioEditor (*this);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::RadioProcessor();
}
#endif
