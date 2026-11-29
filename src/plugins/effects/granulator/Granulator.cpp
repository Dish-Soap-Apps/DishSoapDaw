#include "Granulator.h"
#include "GranulatorEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout GranulatorProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterBool> (
            ParameterID { "freeze", 1 }, "Freeze", false));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "grainSize", 1 }, "Grain Size",
            NormalisableRange<float> (8.0f, 500.0f, 0.1f, 0.38f), 110.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "density", 1 }, "Density",
            NormalisableRange<float> (1.0f, 80.0f, 0.1f, 0.45f), 18.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "position", 1 }, "Memory Position",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.18f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "spray", 1 }, "Position Spray",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.12f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "pitch", 1 }, "Pitch",
            NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "pitchJitter", 1 }, "Pitch Drift",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "reverse", 1 }, "Reverse Chance",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "spread", 1 }, "Stereo Spread",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.55f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "feedback", 1 }, "Feedback",
            NormalisableRange<float> (0.0f, 0.92f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "smooth", 1 }, "Texture Smooth",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.10f));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "window", 1 }, "Grain Window",
            StringArray { "Hann", "Tukey", "Gaussian" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.65f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -1.5f));
        return result;
    }

    GranulatorProcessor::GranulatorProcessor()
        : PluginBase ("Dish Soap Granulator", layout(), false)
    {
        freezeParam = apvts.getRawParameterValue ("freeze");
        grainSizeParam = apvts.getRawParameterValue ("grainSize");
        densityParam = apvts.getRawParameterValue ("density");
        positionParam = apvts.getRawParameterValue ("position");
        sprayParam = apvts.getRawParameterValue ("spray");
        pitchParam = apvts.getRawParameterValue ("pitch");
        pitchJitterParam = apvts.getRawParameterValue ("pitchJitter");
        reverseParam = apvts.getRawParameterValue ("reverse");
        spreadParam = apvts.getRawParameterValue ("spread");
        feedbackParam = apvts.getRawParameterValue ("feedback");
        smoothParam = apvts.getRawParameterValue ("smooth");
        windowParam = apvts.getRawParameterValue ("window");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");
        tailSeconds = 8.0f;

        auto p = [] (const char* name, float size, float density, float position,
                     float spray, float pitch, float drift, float reverse, float spread,
                     float feedback, float smooth, float window, float mix, float output)
        {
            return FactoryPreset { name, {
                { "grainSize", size }, { "density", density }, { "position", position },
                { "spray", spray }, { "pitch", pitch }, { "pitchJitter", drift },
                { "reverse", reverse }, { "spread", spread }, { "feedback", feedback },
                { "smooth", smooth }, { "window", window }, { "mix", mix },
                { "output", output }, { "freeze", 0.0f }
            } };
        };
        factoryPresets = {
            p ("Init",              110, 18, .18f, .12f,   0, .00f, .00f, .55f, .00f, .10f, 0, .65f, -2.5f),
            p ("Soft Focus",        180, 24, .22f, .18f,   0, .02f, .06f, .72f, .08f, .42f, 2, .58f, -2.8f),
            p ("Glass Rain",         42, 38, .35f, .72f,  12, .18f, .24f, .95f, .18f, .08f, 0, .72f, -4.0f),
            p ("Velvet Cloud",      320, 34, .55f, .40f,  -7, .08f, .14f, .92f, .28f, .65f, 2, .78f, -3.6f),
            p ("Frozen Choir",      260, 30, .62f, .24f,  12, .02f, .18f, .88f, .35f, .48f, 2, .82f, -2.8f),
            p ("Reverse Halo",      210, 26, .48f, .30f,   7, .04f, .92f, .82f, .24f, .36f, 0, .76f, -0.9f),
            p ("Micro Sparkle",      14, 62, .12f, .65f,  19, .32f, .34f, 1.00f, .12f, .04f, 1, .64f, -4.9f),
            p ("Low Orbit",         280, 28, .44f, .28f, -12, .06f, .08f, .86f, .42f, .58f, 2, .78f, -4.2f),
            p ("Octave Mist",       145, 26, .38f, .34f,  12, .05f, .12f, .90f, .18f, .32f, 0, .68f, -3.4f),
            p ("Fifth Dimension",   130, 25, .40f, .30f,   7, .08f, .18f, .88f, .24f, .28f, 0, .70f, -3.3f),
            p ("Tape Confetti",      58, 45, .25f, .78f,  -5, .24f, .46f, .96f, .36f, .28f, 1, .80f, -6.0f),
            p ("Memory Swarm",       84, 58, .70f, .88f,   0, .30f, .50f, 1.00f, .52f, .18f, 0, .86f, -2.6f),
            p ("Slow Constellation",420, 14, .78f, .62f,   5, .10f, .36f, 1.00f, .46f, .62f, 2, .82f, -2.8f),
            p ("Chopped Crystal",    24, 54, .18f, .34f,   0, .04f, .08f, .78f, .08f, .02f, 1, .74f, -4.8f),
            p ("Underwater Film",   240, 30, .42f, .45f,  -3, .12f, .22f, .72f, .48f, .88f, 2, .80f, -3.4f),
            p ("Stereo Fireflies",   72, 34, .32f, .58f,   7, .14f, .28f, 1.00f, .12f, .16f, 0, .66f, -2.9f),
            p ("Broken Carousel",   125, 31, .60f, .80f,  -7, .36f, .62f, .95f, .58f, .24f, 1, .88f, -5.2f),
            p ("Breathing Pad",     380, 36, .52f, .18f,   0, .03f, .12f, .84f, .62f, .72f, 2, .84f, -5.4f),
            p ("Ghost Notes",       190, 18, .82f, .48f,  12, .12f, .68f, .90f, .38f, .55f, 2, .74f, -1.5f),
            p ("Submerged Reverse", 300, 25, .68f, .42f, -12, .05f, 1.00f, .76f, .55f, .84f, 2, .84f,  2.6f),
            p ("Percussion Dust",    18, 48, .10f, .48f,   0, .20f, .20f, .92f, .06f, .05f, 1, .56f, -3.8f),
            p ("Infinite Window",   450, 40, .88f, .16f,   0, .01f, .12f, .90f, .74f, .52f, 2, .90f, -4.8f),
            p ("Alien Broadcast",    48, 52, .74f, .94f,  17, .62f, .74f, 1.00f, .72f, .22f, 1, .92f, -3.7f),
            p ("Disintegrate",       10, 76, .92f, 1.00f, -19, .94f, .86f, 1.00f, .82f, .08f, 1, 1.00f, -2.6f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    void GranulatorProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = juce::jmax (8000.0, sampleRate);
        const int memorySamples = (int) std::ceil (sr * 8.0) + 8;
        for (auto& channel : memory)
            channel.assign ((size_t) memorySamples, 0.0f);
        clearMemoryOnAudioThread();
        randomState = 0x4752414eu;
        mixSmooth.reset (sr, 0.02);
        outputSmooth.reset (sr, 0.02);
        mixSmooth.setCurrentAndTargetValue (mixParam->load());
        outputSmooth.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (outputParam->load()));
    }

    void GranulatorProcessor::clearMemoryOnAudioThread() noexcept
    {
        for (auto& channel : memory)
            std::fill (channel.begin(), channel.end(), 0.0f);
        for (auto& grain : grains) grain = {};
        feedbackState.fill (0.0f);
        smoothState.fill (0.0f);
        dcInput.fill (0.0f);
        dcOutput.fill (0.0f);
        writeIndex = validSamples = 0;
        samplesToNextGrain = 0.0;
        for (auto& column : uiMemoryPeak) column.store (0.0f, std::memory_order_relaxed);
        displayColumn = 0;
        displayPeak = 0.0f;
        clearRequested.store (false, std::memory_order_release);
    }

    float GranulatorProcessor::randomUnit() noexcept
    {
        randomState ^= randomState << 13;
        randomState ^= randomState >> 17;
        randomState ^= randomState << 5;
        return (float) (randomState & 0x00ffffffu) / 16777216.0f;
    }

    void GranulatorProcessor::launchGrain (
        int grainLength, float position, float spray, float pitch,
        float pitchJitter, float reverseChance, float stereoSpread) noexcept
    {
        if (memory[0].empty() || validSamples < 16) return;
        auto found = grains.end();
        for (auto it = grains.begin(); it != grains.end(); ++it)
            if (! it->active) { found = it; break; }
        if (found == grains.end())
            found = std::min_element (grains.begin(), grains.end(), [] (const Grain& a, const Grain& b)
            {
                return (float) a.age / (float) juce::jmax (1, a.length)
                     > (float) b.age / (float) juce::jmax (1, b.length);
            });

        auto& grain = *found;
        grain.active = true;
        grain.age = 0;
        grain.length = juce::jlimit (16, (int) memory[0].size() / 2, grainLength);
        const float semitones = pitch + randomBipolar() * pitchJitter * 12.0f;
        const float ratio = std::pow (2.0f, semitones / 12.0f);
        const bool reversed = randomUnit() < reverseChance;
        grain.increment = reversed ? -(double) ratio : (double) ratio;

        const int available = juce::jmax (16, validSamples - 8);
        const double baseDelay = (0.025 + (double) position * 7.55) * sr;
        const double sprayOffset = (double) randomBipolar() * (double) spray * sr * 1.8;
        const double forwardLookback = reversed ? 0.0
            : (double) grain.length * (double) ratio;
        const double delay = juce::jlimit (8.0, (double) available,
                                           baseDelay + sprayOffset + forwardLookback);
        grain.position = (double) writeIndex - delay;
        const double size = (double) memory[0].size();
        while (grain.position < 0.0) grain.position += size;
        while (grain.position >= size) grain.position -= size;

        const float pan = randomBipolar() * stereoSpread;
        const float angle = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        grain.gainLeft = std::cos (angle);
        grain.gainRight = std::sin (angle);
    }

    float GranulatorProcessor::readMemory (int channel, double position) const noexcept
    {
        const auto& source = memory[(size_t) juce::jlimit (0, 1, channel)];
        if (source.empty()) return 0.0f;
        const int size = (int) source.size();
        while (position < 0.0) position += (double) size;
        while (position >= (double) size) position -= (double) size;
        const int i1 = (int) position;
        const int i0 = (i1 + size - 1) % size;
        const int i2 = (i1 + 1) % size;
        const int i3 = (i1 + 2) % size;
        const float fraction = (float) (position - (double) i1);
        const float y0 = source[(size_t) i0], y1 = source[(size_t) i1];
        const float y2 = source[(size_t) i2], y3 = source[(size_t) i3];
        const float a0 = y3 - y2 - y0 + y1;
        const float a1 = y0 - y1 - a0;
        const float a2 = y2 - y0;
        return ((a0 * fraction + a1) * fraction + a2) * fraction + y1;
    }

    float GranulatorProcessor::windowValue (int shape, float phase) const noexcept
    {
        phase = juce::jlimit (0.0f, 1.0f, phase);
        if (shape == 1)
        {
            constexpr float edge = 0.22f;
            if (phase < edge)
                return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * phase / edge);
            if (phase > 1.0f - edge)
                return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * (1.0f - phase) / edge);
            return 1.0f;
        }
        if (shape == 2)
        {
            const float x = (phase - 0.5f) / 0.235f;
            return std::exp (-0.5f * x * x);
        }
        return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * phase);
    }

    void GranulatorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;
        if (clearRequested.exchange (false, std::memory_order_acq_rel))
            clearMemoryOnAudioThread();

        const int channels = juce::jmin (2, buffer.getNumChannels());
        if (channels == 0 || memory[0].empty()) return;
        const bool frozen = freezeParam->load() > 0.5f;
        const int grainLength = juce::jlimit (16, (int) memory[0].size() / 2,
            (int) std::round (grainSizeParam->load() * 0.001 * sr));
        const float density = juce::jlimit (1.0f, 80.0f, densityParam->load());
        const float position = positionParam->load();
        const float spray = sprayParam->load();
        const float pitch = pitchParam->load();
        const float pitchJitter = pitchJitterParam->load();
        const float reverse = reverseParam->load();
        const float spread = spreadParam->load();
        const float feedback = feedbackParam->load();
        const float smooth = smoothParam->load();
        const int window = juce::jlimit (0, 2, (int) windowParam->load());
        const float cutoff = 18000.0f * std::pow (0.055f, smooth);
        const float smoothCoefficient = 1.0f - std::exp (
            -juce::MathConstants<float>::twoPi * cutoff / (float) sr);
        const float dcCoefficient = std::exp (
            -juce::MathConstants<float>::twoPi * 12.0f / (float) sr);
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            const float inputLeft = buffer.getSample (0, sample);
            const float inputRight = channels > 1 ? buffer.getSample (1, sample) : inputLeft;
            if (! frozen)
            {
                memory[0][(size_t) writeIndex] = juce::jlimit (-2.0f, 2.0f,
                    inputLeft + feedbackState[0] * feedback);
                memory[1][(size_t) writeIndex] = juce::jlimit (-2.0f, 2.0f,
                    inputRight + feedbackState[1] * feedback);
                // Display only: the peak of what is recorded, slice by slice.
                const int column = juce::jlimit (0, memoryColumns - 1,
                    (int) ((std::int64_t) writeIndex * memoryColumns / (std::int64_t) memory[0].size()));
                if (column != displayColumn)
                {
                    uiMemoryPeak[(size_t) displayColumn].store (displayPeak, std::memory_order_relaxed);
                    displayColumn = column;
                    displayPeak = 0.0f;
                }
                displayPeak = juce::jmax (displayPeak, std::abs (memory[0][(size_t) writeIndex]),
                                          std::abs (memory[1][(size_t) writeIndex]));
                writeIndex = (writeIndex + 1) % (int) memory[0].size();
                validSamples = juce::jmin ((int) memory[0].size(), validSamples + 1);
            }

            if (samplesToNextGrain <= 0.0)
            {
                launchGrain (grainLength, position, spray, pitch, pitchJitter, reverse, spread);
                const float timingScatter = 1.0f + randomBipolar() * spray * 0.32f;
                samplesToNextGrain += sr / (double) density * (double) juce::jmax (0.35f, timingScatter);
            }
            samplesToNextGrain -= 1.0;

            float wetLeft = 0.0f, wetRight = 0.0f;
            int active = 0;
            for (auto& grain : grains)
            {
                if (! grain.active) continue;
                const float phase = (float) grain.age / (float) juce::jmax (1, grain.length - 1);
                const float envelope = windowValue (window, phase);
                wetLeft += readMemory (0, grain.position) * envelope * grain.gainLeft;
                wetRight += readMemory (1, grain.position) * envelope * grain.gainRight;
                grain.position += grain.increment;
                const double size = (double) memory[0].size();
                if (grain.position < 0.0) grain.position += size;
                else if (grain.position >= size) grain.position -= size;
                if (++grain.age >= grain.length) grain.active = false;
                ++active;
            }
            const float normalization = 1.25f / std::sqrt ((float) juce::jmax (1, active));
            wetLeft *= normalization;
            wetRight *= normalization;
            smoothState[0] += (wetLeft - smoothState[0]) * smoothCoefficient;
            smoothState[1] += (wetRight - smoothState[1]) * smoothCoefficient;
            for (int channel = 0; channel < 2; ++channel)
            {
                const float highpassed = smoothState[(size_t) channel] - dcInput[(size_t) channel]
                    + dcCoefficient * dcOutput[(size_t) channel];
                dcInput[(size_t) channel] = smoothState[(size_t) channel];
                dcOutput[(size_t) channel] = highpassed;
                feedbackState[(size_t) channel] = std::tanh (highpassed);
            }

            const float mix = mixSmooth.getNextValue();
            const float gain = outputSmooth.getNextValue();
            float outputLeft = (inputLeft + (feedbackState[0] - inputLeft) * mix) * gain;
            float outputRight = (inputRight + (feedbackState[1] - inputRight) * mix) * gain;
            auto protect = [] (float value)
            {
                const float magnitude = std::abs (value);
                if (magnitude <= 0.98f) return value;
                return std::copysign (0.98f + 0.02f * std::tanh ((magnitude - 0.98f) * 5.0f), value);
            };
            buffer.setSample (0, sample, protect (outputLeft));
            if (channels > 1) buffer.setSample (1, sample, protect (outputRight));
        }

        int activeCount = 0;
        for (int index = 0; index < maximumGrains; ++index)
        {
            const auto& grain = grains[(size_t) index];
            const float phase = grain.active
                ? (float) grain.age / (float) juce::jmax (1, grain.length) : -1.0f;
            uiGrainPhase[(size_t) index].store (phase, std::memory_order_relaxed);
            const float pan = grain.gainRight * grain.gainRight - grain.gainLeft * grain.gainLeft;
            uiGrainPan[(size_t) index].store (pan, std::memory_order_relaxed);
            if (grain.active) ++activeCount;
            // Where the grain is reading, as a distance behind the record head.
            const double ringSize = (double) memory[0].size();
            double behind = (double) writeIndex - grain.position;
            if (behind < 0.0) behind += ringSize;
            uiGrainAgo[(size_t) index].store ((float) (behind / ringSize), std::memory_order_relaxed);
            uiGrainRate[(size_t) index].store ((float) grain.increment, std::memory_order_relaxed);
        }
        if (! frozen)
            uiMemoryPeak[(size_t) displayColumn].store (displayPeak, std::memory_order_relaxed);
        uiMemoryWrite.store ((float) writeIndex / (float) memory[0].size(), std::memory_order_relaxed);
        uiActiveGrains.store (activeCount, std::memory_order_relaxed);
        uiMemoryFill.store ((float) validSamples / (float) memory[0].size(), std::memory_order_relaxed);
        uiFrozen.store (frozen, std::memory_order_relaxed);

        for (int channel = channels; channel < buffer.getNumChannels(); ++channel)
            buffer.clear (channel, 0, buffer.getNumSamples());
    }

    juce::AudioProcessorEditor* GranulatorProcessor::createEditor()
    {
        return new GranulatorEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::GranulatorProcessor();
}
#endif
