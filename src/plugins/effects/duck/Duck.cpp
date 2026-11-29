#include "Duck.h"
#include "DuckEditor.h"
#include "dsp/Dynamics.h"
#include <algorithm>
#include <cmath>

namespace dishsoap
{
    juce::StringArray DuckProcessor::divisions()
    {
        return { "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T",
                 "1/16.", "1/16", "1/16T", "1/32", "1/32T" };
    }

    double DuckProcessor::beatsPerStep (int index) noexcept
    {
        static constexpr double beats[] { 4.0, 2.0, 1.5, 1.0, 2.0 / 3.0, 0.75, 0.5,
                                          1.0 / 3.0, 0.375, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0 };
        return beats[juce::jlimit (0, 12, index)];
    }

    float DuckProcessor::rhythmicEnvelope (double elapsed, double period,
                                            double a, double h, double r) noexcept
    {
        if (! std::isfinite (elapsed) || ! std::isfinite (period) || period <= 0.0)
            return 0.0f;
        a = std::max (0.0001, a * 0.001);
        h = std::max (0.0, h * 0.001);
        r = std::max (0.001, r * 0.001);
        const double scale = std::min (1.0, period / (a + h + r));
        a *= scale; h *= scale; r *= scale;
        if (elapsed < 0.0 || elapsed >= a + h + r) return 0.0f;
        if (elapsed < a)
            return (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * elapsed / a));
        if (elapsed < a + h) return 1.0f;
        return (float) (0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (elapsed - a - h) / r));
    }

    juce::AudioProcessorValueTreeState::ParameterLayout DuckProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout l;
        const auto choice = [&] (const char* id, const char* name, StringArray names, int initial)
        { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, names, initial)); };
        const auto number = [&] (const char* id, const char* name, float low, float high,
                                float interval, float skew, float initial, const char* unit)
        {
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
                NormalisableRange<float> (low, high, interval, skew), initial,
                AudioParameterFloatAttributes().withLabel (unit)));
        };
        choice ("mode", "Mode", { "External", "Auto", "Pattern" }, 1);
        choice ("detector", "Detector input", { "External sidechain", "Main input" }, 0);
        choice ("clock", "Clock", { "Host transport", "Manual tempo" }, 0);
        choice ("division", "Duck interval / step grid", divisions(), 3);
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "steps", 1 }, "Pattern length", 1, 16, 16));
        number ("tempo", "Manual tempo", 30, 300, 0.1f, 1, 120, "BPM");
        number ("depth", "Maximum duck", 0, 60, 0.1f, 1, 12, "dB");
        number ("attack", "Attack", 0.1f, 100, 0.1f, 0.4f, 5, "ms");
        number ("hold", "Hold", 0, 250, 0.1f, 0.5f, 0, "ms");
        number ("release", "Release", 5, 1500, 0.1f, 0.4f, 180, "ms");
        number ("threshold", "Threshold", -60, 0, 0.1f, 1, -24, "dB");
        number ("ratio", "Ratio", 1, 20, 0.1f, 0.5f, 4, ":1");
        number ("knee", "Knee", 0, 24, 0.1f, 1, 6, "dB");
        number ("highpass", "Key high-pass", 20, 2000, 1, 0.3f, 20, "Hz");
        number ("mix", "Mix", 0, 100, 0.1f, 1, 100, "%");
        number ("output", "Output", -24, 12, 0.1f, 1, 0, "dB");
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
        for (int i = 0; i < maxSteps; ++i)
        {
            const auto id = "step" + String (i + 1);
            const auto name = "Step " + String (i + 1) + " amount";
            number (id.toRawUTF8(), name.toRawUTF8(), 0, 100, 1, 1, i % 4 == 0 ? 100.0f : 0.0f, "%");
        }
        return l;
    }

    DuckProcessor::DuckProcessor() : PluginBase ("Dish Soap Duck", layout(), false, true)
    {
        for (size_t i = 0; i < params.size(); ++i)
            params[i] = apvts.getRawParameterValue (parameterIds[i]);
        for (int i = 0; i < maxSteps; ++i)
            stepParams[(size_t) i] = apvts.getRawParameterValue ("step" + juce::String (i + 1));
        factoryPresets = {
            { "Init - Quarter Duck", {} },
            { "Gentle Pump", { { "depth", 5 }, { "attack", 12 }, { "release", 250 } } },
            { "Eighth Pulse", { { "division", 6 }, { "depth", 14 }, { "release", 210 } } },
            { "Sixteenth Bounce", { { "division", 9 }, { "depth", 9 }, { "attack", 2 }, { "release", 90 } } },
            { "Triplet Pump", { { "division", 7 }, { "depth", 14 }, { "release", 190 } } },
            { "Slow Swell", { { "division", 1 }, { "depth", 24 }, { "hold", 80 }, { "release", 800 } } },
            { "Kick Sidechain", { { "mode", 0 }, { "threshold", -28 }, { "ratio", 8 }, { "depth", 18 }, { "attack", 1 }, { "release", 160 } } },
            { "Voice Over Music", { { "mode", 0 }, { "threshold", -32 }, { "ratio", 4 }, { "depth", 12 }, { "attack", 15 }, { "hold", 120 }, { "release", 450 }, { "highpass", 100 } } },
            { "Subtle External", { { "mode", 0 }, { "depth", 4 }, { "ratio", 2 }, { "knee", 12 }, { "release", 220 } } },
            { "Four On The Floor", { { "mode", 2 }, { "division", 9 }, { "release", 110 }, { "depth", 18 } } },
            { "Offbeat Pattern", { { "mode", 2 }, { "division", 6 }, { "steps", 8 }, { "step1", 0 }, { "step3", 100 }, { "step5", 0 }, { "step7", 100 } } },
            { "Three Step Movement", { { "mode", 2 }, { "division", 6 }, { "steps", 3 }, { "step1", 100 }, { "step2", 35 }, { "step3", 70 }, { "depth", 15 } } }
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    bool DuckProcessor::isBusesLayoutSupported (const BusesLayout& buses) const
    {
        return buses.inputBuses.size() >= 1 && buses.inputBuses.size() <= 2
            && buses.outputBuses.size() == 1 && PluginBase::isBusesLayoutSupported (buses);
    }

    float DuckProcessor::value (Param p) const noexcept
    {
        const auto v = params[(size_t) p]->load (std::memory_order_relaxed);
        return std::isfinite (v) ? v : 0.0f;
    }

    void DuckProcessor::prepareToPlay (double rate, int)
    {
        sr = std::isfinite (rate) && rate >= 8000.0 && rate <= 768000.0 ? rate : 48000.0;
        setLatencySamples (0);
        wet.reset (sr, 0.01); outputGain.reset (sr, 0.01); enabled.reset (sr, 0.005);
        scopeHop = juce::jmax (1, (int) (sr / 200.0));
        reset();
    }

    void DuckProcessor::reset()
    {
        freeBeats = 0.0;
        detectorPeak = heldReduction = externalReduction = smoothedReduction = 0.0f;
        holdRemaining = scopeCounter = 0; scopePeak = 0.0f; lastHighpass = -1.0f;
        for (auto& filter : keyFilters) filter.reset();
        for (auto& point : scope) point.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
        wet.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, value (mix) * 0.01f));
        outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, value (output))));
        enabled.setCurrentAndTargetValue (value (bypass) > 0.5f ? 0.0f : 1.0f);
        uiReductionDb.store (0.0f); uiKeyDb.store (-100.0f); uiOutputDb.store (-100.0f); uiStep.store (-1);
    }

    juce::AudioProcessorEditor* DuckProcessor::createEditor() { return new DuckEditor (*this); }
    void DuckProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process (b, false); }
    void DuckProcessor::processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process (b, true); }

    void DuckProcessor::process (juce::AudioBuffer<float>& buffer, bool hostBypass)
    {
        juce::ScopedNoDenormals noDenormals;
        if (buffer.getNumSamples() == 0 || buffer.getNumChannels() < getTotalNumInputChannels()
            || buffer.getNumChannels() < getTotalNumOutputChannels()) return;
        auto main = getBusBuffer (buffer, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
        const bool mainDetector = value (detector) > 0.5f;
        const bool connected = mainDetector || side.getNumChannels() > 0;
        const int selectedMode = (int) juce::jlimit (0.0f, 2.0f, value (mode));
        const int length = (int) juce::jlimit (1.0f, (float) maxSteps, value (steps));
        const double beats = beatsPerStep ((int) juce::jlimit (0.0f, 12.0f, value (division)));
        const double a = juce::jlimit (0.1, 100.0, (double) value (attack));
        const double h = juce::jlimit (0.0, 250.0, (double) value (hold));
        const double r = juce::jlimit (5.0, 1500.0, (double) value (release));
        const float maximum = juce::jlimit (0.0f, 60.0f, value (depth));
        const float thresholdDb = juce::jlimit (-60.0f, 0.0f, value (threshold));
        const float compressionRatio = juce::jlimit (1.0f, 20.0f, value (ratio));
        const float kneeDb = juce::jlimit (0.0f, 24.0f, value (knee));
        const float frequency = juce::jlimit (20.0f, 2000.0f, value (highpass));
        if (std::abs (frequency - lastHighpass) > 0.1f)
        {
            for (auto& filter : keyFilters) filter.makeHighpass (sr, frequency, 0.707f);
            lastHighpass = frequency;
        }
        std::array<float, maxSteps> amounts {};
        for (int i = 0; i < maxSteps; ++i)
        {
            const float v = stepParams[(size_t) i]->load (std::memory_order_relaxed);
            amounts[(size_t) i] = std::isfinite (v) ? juce::jlimit (0.0f, 1.0f, v * 0.01f) : 0.0f;
        }

        double bpm = juce::jlimit (30.0, 300.0, (double) value (tempo));
        double startBeats = freeBeats;
        bool running = true, hostClock = false, hostTempo = false;
        if (value (clock) < 0.5f)
            if (auto* playhead = getPlayHead())
                if (const auto position = playhead->getPosition())
                {
                    running = position->getIsPlaying();
                    if (const auto hostBpm = position->getBpm(); hostBpm && std::isfinite (*hostBpm)
                        && *hostBpm >= 10.0 && *hostBpm <= 600.0)
                    { bpm = *hostBpm; hostTempo = true; }
                    if (const auto ppq = position->getPpqPosition(); ppq && std::isfinite (*ppq)
                        && std::abs (*ppq) < 1.0e9)
                    { startBeats = *ppq; hostClock = true; }
                }
        const double increment = bpm / (60.0 * sr);
        const double period = beats * 60.0 / bpm;
        wet.setTargetValue (juce::jlimit (0.0f, 1.0f, value (mix) * 0.01f));
        outputGain.setTargetValue (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, value (output))));
        enabled.setTargetValue (hostBypass || value (bypass) > 0.5f ? 0.0f : 1.0f);
        const float attackCoefficient = (float) std::exp (-1.0 / (a * 0.001 * sr));
        const float releaseCoefficient = (float) std::exp (-1.0 / (r * 0.001 * sr));
        const float detectorDecay = (float) std::exp (-1.0 / (0.005 * sr));
        const float smoothing = (float) std::exp (-1.0 / (0.001 * sr));
        float blockReduction = 0.0f, keyPeak = 0.0f, outputPeak = 0.0f;
        int currentStep = -1;
        const auto finite = [] (float x) { return std::isfinite (x) ? x : 0.0f; };
        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            float key = 0.0f;
            const int keyChannels = mainDetector ? main.getNumChannels() : side.getNumChannels();
            for (int ch = 0; ch < juce::jmin (2, keyChannels); ++ch)
            {
                const float x = juce::jlimit (-1.0e6f, 1.0e6f,
                    finite (mainDetector ? main.getSample (ch, sample) : side.getSample (ch, sample)));
                const float filtered = finite (keyFilters[(size_t) ch].process (x));
                key = juce::jmax (key, std::abs (frequency > 20.5f ? filtered : x));
            }
            keyPeak = juce::jmax (keyPeak, key);
            detectorPeak = juce::jmax (key, detectorPeak * detectorDecay);
            const float target = juce::jlimit (0.0f, maximum, -dsp::compressorGainDb (
                juce::Decibels::gainToDecibels (detectorPeak, -100.0f), thresholdDb, compressionRatio, kneeDb));
            if (target >= heldReduction)
            { heldReduction = target; holdRemaining = (int) (h * 0.001 * sr); }
            else if (holdRemaining > 0) --holdRemaining;
            else heldReduction = target;
            const float coefficient = heldReduction > externalReduction ? attackCoefficient : releaseCoefficient;
            externalReduction = heldReduction + coefficient * (externalReduction - heldReduction);

            float reduction = externalReduction;
            if (selectedMode != (int) Mode::external)
            {
                reduction = 0.0f;
                if (running)
                {
                    const double stepPosition = (startBeats + (double) sample * increment) / beats;
                    const double whole = std::floor (stepPosition + 1.0e-10);
                    const double phase = juce::jlimit (0.0, 1.0, stepPosition - whole);
                    currentStep = (int) std::fmod (whole, (double) length);
                    if (currentStep < 0) currentStep += length;
                    const float amount = selectedMode == (int) Mode::pattern ? amounts[(size_t) currentStep] : 1.0f;
                    reduction = maximum * amount * rhythmicEnvelope (phase * period, period, a, h, r);
                }
            }
            // Smooth mode/step/automation/seek discontinuities, including bypass.
            smoothedReduction = reduction + smoothing * (smoothedReduction - reduction);
            const float duckGain = juce::Decibels::decibelsToGain (-smoothedReduction);
            const float processedGain = (1.0f + wet.getNextValue() * (duckGain - 1.0f)) * outputGain.getNextValue();
            const float on = enabled.getNextValue();
            const float gain = 1.0f + on * (processedGain - 1.0f);
            for (int ch = 0; ch < main.getNumChannels(); ++ch)
            {
                const float out = finite (finite (main.getSample (ch, sample)) * gain);
                main.setSample (ch, sample, out);
                outputPeak = juce::jmax (outputPeak, std::abs (out));
            }
            const float effectiveReduction = -juce::Decibels::gainToDecibels (
                1.0f + on * wet.getCurrentValue() * (duckGain - 1.0f), -100.0f);
            blockReduction = juce::jmax (blockReduction, effectiveReduction);
            scopePeak = juce::jmax (scopePeak, effectiveReduction);
            if (++scopeCounter >= scopeHop)
            {
                const auto index = scopeWrite.load (std::memory_order_relaxed);
                scope[(size_t) index].store (scopePeak, std::memory_order_relaxed);
                scopeWrite.store ((index + 1) % scopeSize, std::memory_order_relaxed);
                scopeCounter = 0; scopePeak = 0.0f;
            }
        }
        if (running) freeBeats = startBeats + increment * (double) main.getNumSamples();
        // Retain pattern phase indefinitely in manual mode without losing precision.
        if (! hostClock && freeBeats > 65536.0) freeBeats = std::fmod (freeBeats, beats * (double) length);
        uiStep.store (selectedMode == (int) Mode::pattern ? currentStep : -1, std::memory_order_relaxed);
        uiReductionDb.store (blockReduction, std::memory_order_relaxed);
        uiKeyDb.store (juce::Decibels::gainToDecibels (keyPeak, -100.0f), std::memory_order_relaxed);
        uiOutputDb.store (juce::Decibels::gainToDecibels (outputPeak, -100.0f), std::memory_order_relaxed);
        uiKeyConnected.store (connected, std::memory_order_relaxed);
        uiHostClock.store (hostClock && hostTempo, std::memory_order_relaxed);
        uiRunning.store (running, std::memory_order_relaxed);
        uiTempo.store (bpm, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::DuckProcessor(); }
#endif
