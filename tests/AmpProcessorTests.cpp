#include <catch2/catch_test_macros.hpp>

#include "effects/ampsim/AmpSim.h"
#include "core/SampleIO.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

using namespace dishsoap;

namespace
{
    struct AmpJuceFixture { juce::ScopedJuceInitialiser_GUI initialiseJuce; };
    void setRealValue (AmpSimProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct RenderStats
    {
        bool finite = true;
        float peak = 0.0f;
        double leftEnergy = 0.0, rightEnergy = 0.0;
    };

    RenderStats processTone (AmpSimProcessor& processor, double sampleRate,
                             int totalSamples, float amplitude,
                             bool leftOnly = false, float frequency = 997.0f)
    {
        constexpr int blockSize = 128;
        RenderStats stats;
        juce::MidiBuffer noMidi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> block (2, count);
            block.clear();
            for (int sample = 0; sample < count; ++sample)
            {
                const float value = amplitude * (float) std::sin (
                    2.0 * juce::MathConstants<double>::pi * frequency
                    * (double) (position + sample) / sampleRate);
                block.setSample (0, sample, value);
                if (! leftOnly)
                    block.setSample (1, sample, value);
            }
            processor.processBlock (block, noMidi);
            for (int sample = 0; sample < count; ++sample)
                for (int channel = 0; channel < 2; ++channel)
                {
                    const float value = block.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    if (position + sample > totalSamples / 2)
                    {
                        if (channel == 0) stats.leftEnergy += (double) value * value;
                        else              stats.rightEnergy += (double) value * value;
                    }
                }
        }
        return stats;
    }

    double energyDb (double value)
    {
        return 10.0 * std::log10 (std::max (value, 1.0e-30));
    }

    juce::AudioBuffer<float> renderSignal (AmpSimProcessor& processor,
                                          const juce::AudioBuffer<float>& input,
                                          const std::vector<int>& blockSizes = { 128 })
    {
        juce::AudioBuffer<float> output (input);
        juce::MidiBuffer midi;
        int block = 0;
        for (int start = 0; start < output.getNumSamples();)
        {
            const int count = std::min (blockSizes[(size_t) block++ % blockSizes.size()],
                                        output.getNumSamples() - start);
            juce::AudioBuffer<float> view (output.getArrayOfWritePointers(), output.getNumChannels(), start, count);
            processor.processBlock (view, midi);
            start += count;
        }
        return output;
    }

    juce::AudioBuffer<float> testSignal (int channels = 2, int samples = 12000)
    {
        juce::AudioBuffer<float> audio (channels, samples);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < samples; ++i)
                audio.setSample (ch, i, .09f * (float) std::sin (i * .057 + ch * .4));
        return audio;
    }

    float maximumDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        float difference = 0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                difference = std::max (difference, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return difference;
    }

    void writeTestIR (const juce::File& file, bool silent = false)
    {
        juce::AudioBuffer<float> ir (2, 256);
        ir.clear();
        if (! silent)
        {
            ir.setSample (0, 0, .7f); ir.setSample (0, 7, -.2f);
            ir.setSample (1, 0, .6f); ir.setSample (1, 11, .2f);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (48000).withNumChannels (2).withBitsPerSample (32)
            .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples()));
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp supports matching mono and stereo layouts")
{
    AmpSimProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono());
    mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp reports stable FIR oversampling latency at production rates")
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        AmpSimProcessor processor;
        processor.prepareToPlay (rate, 512);
        INFO ("sample rate " << rate);
        std::cout << "Amp latency @ " << rate << " Hz: "
                  << processor.getLatencySamples() << " samples\n";
        CHECK (processor.getLatencySamples() > 0);
        CHECK (processor.getLatencySamples() < 128);
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp gate attenuates sub-threshold input without muting an open signal")
{
    constexpr double rate = 48000.0;
    constexpr int samples = 24000;
    AmpSimProcessor open, gated, loud;
    for (auto* processor : { &open, &gated, &loud })
    {
        processor->setCurrentProgram (8); // Direct (no cab)
        processor->prepareToPlay (rate, 128);
    }
    setRealValue (open, "gate", -80.0f);
    setRealValue (gated, "gate", -45.0f);
    setRealValue (loud, "gate", -45.0f);

    const auto belowOpen = processTone (open, rate, samples, 0.001f);
    const auto belowGated = processTone (gated, rate, samples, 0.001f);
    const auto aboveGated = processTone (loud, rate, samples, 0.1f);
    CHECK (energyDb (belowGated.leftEnergy) < energyDb (belowOpen.leftEnergy) - 24.0);
    CHECK (aboveGated.leftEnergy > belowGated.leftEnergy * 1000.0);
    CHECK (belowGated.finite);
    CHECK (aboveGated.finite);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp keeps dry stereo channels independent and bounded")
{
    AmpSimProcessor processor;
    processor.setCurrentProgram (8); // no cabinet or reverb
    processor.prepareToPlay (48000.0, 128);
    const auto stats = processTone (processor, 48000.0, 24000, 0.12f, true);
    CHECK (stats.finite);
    CHECK (stats.peak > 0.001f);
    CHECK (stats.peak < 2.0f);
    CHECK (stats.leftEnergy > 1.0e-6);
    CHECK (stats.rightEnergy < 1.0e-10);
    CHECK (stats.rightEnergy < stats.leftEnergy * 1.0e-8);
}

TEST_CASE_METHOD (AmpJuceFixture, "Every Amp factory program renders finite bounded audio")
{
    AmpSimProcessor names;
    CHECK (names.getNumPrograms() == 56);
    CHECK (names.getProgramName (0) == "Clean Combo");
    CHECK (names.getProgramName (6) == "Modern Metal");
    CHECK (names.getProgramName (12) == "Doom Fuzz");
    CHECK (names.getProgramName (19) == "Bass: Modern Grind");
    CHECK (names.getProgramName (24) == "Rig: Modern Chug");
    CHECK (names.getProgramName (31) == "Rig: Bass Grind");
    CHECK (names.getProgramName (48) == "Boutique: Twin Glass");
    CHECK (names.getProgramName (52) == "Boutique: 5150 Tight Metal");
    CHECK (names.getProgramName (55) == "Rig: Bent Toy Fuzz");

    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        AmpSimProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (48000.0, 128);
        const auto stats = processTone (processor, 48000.0, 12000, 0.11f);
        INFO ("program " << program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.peak > 0.0001f);
        CHECK (stats.peak < 2.0f);
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp pedalboard models every pedal safely and preserves ordered slot state")
{
    for (int type = 1; type <= 9; ++type)
    {
        AmpSimProcessor processor;
        processor.setCurrentProgram (8); // direct amp/cab bypass keeps the pedal exposed
        setRealValue (processor, "pedal1type", (float) type);
        setRealValue (processor, "pedal1where", type >= 7 ? 1.0f : 0.0f);
        setRealValue (processor, "pedal1amount", 0.67f);
        setRealValue (processor, "pedal1tone", 0.58f);
        setRealValue (processor, "pedal1mix", 0.82f);
        setRealValue (processor, "pedal1level", -2.0f);
        processor.prepareToPlay (48000.0, 128);
        const auto stats = processTone (processor, 48000.0, 24000, 0.08f,
                                        false, type == 9 ? 311.0f : 997.0f);
        INFO ("pedal type " << type);
        CHECK (stats.finite);
        CHECK (stats.peak > 0.0001f);
        CHECK (stats.peak < 4.0f);
    }

    AmpSimProcessor ordered;
    setRealValue (ordered, "pedal1type", 3.0f);
    setRealValue (ordered, "pedal1amount", 0.21f);
    setRealValue (ordered, "pedal2type", 9.0f);
    setRealValue (ordered, "pedal2amount", 0.73f);
    ordered.swapPedals (0, 1);
    CHECK (std::abs (ordered.getState().getRawParameterValue ("pedal1type")->load() - 9.0f) < 1.0e-5f);
    CHECK (std::abs (ordered.getState().getRawParameterValue ("pedal1amount")->load() - 0.73f) < 1.0e-5f);
    CHECK (std::abs (ordered.getState().getRawParameterValue ("pedal2type")->load() - 3.0f) < 1.0e-5f);
    CHECK (std::abs (ordered.getState().getRawParameterValue ("pedal2amount")->load() - 0.21f) < 1.0e-5f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp pedal placement and physical power section change the transfer response")
{
    AmpSimProcessor front, loop;
    for (auto* processor : { &front, &loop })
    {
        processor->setCurrentProgram (8);
        setRealValue (*processor, "channel", 2.0f);
        setRealValue (*processor, "drive", 25.0f);
        setRealValue (*processor, "pedal1type", 3.0f);
        setRealValue (*processor, "pedal1amount", 0.48f);
        setRealValue (*processor, "pedal1tone", 0.72f);
        setRealValue (*processor, "pedal1mix", 1.0f);
    }
    setRealValue (front, "pedal1where", 0.0f);
    setRealValue (loop, "pedal1where", 1.0f);
    front.prepareToPlay (48000.0, 128);
    loop.prepareToPlay (48000.0, 128);
    const auto frontStats = processTone (front, 48000.0, 24000, 0.09f, false, 330.0f);
    const auto loopStats = processTone (loop, 48000.0, 24000, 0.09f, false, 330.0f);
    CHECK (frontStats.finite);
    CHECK (loopStats.finite);
    CHECK (std::abs (energyDb (frontStats.leftEnergy) - energyDb (loopStats.leftEnergy)) > 0.05);

    AmpSimProcessor lowPower, drivenPower;
    for (auto* processor : { &lowPower, &drivenPower })
    {
        processor->setCurrentProgram (8);
        setRealValue (*processor, "channel", 0.0f);
        setRealValue (*processor, "drive", 8.0f);
        setRealValue (*processor, "master", 0.82f);
    }
    setRealValue (lowPower, "power", 0.0f);
    setRealValue (drivenPower, "power", 1.0f);
    lowPower.prepareToPlay (48000.0, 128);
    drivenPower.prepareToPlay (48000.0, 128);
    const auto lowStats = processTone (lowPower, 48000.0, 24000, 0.16f, false, 220.0f);
    const auto drivenStats = processTone (drivenPower, 48000.0, 24000, 0.16f, false, 220.0f);
    CHECK (lowStats.finite);
    CHECK (drivenStats.finite);
    CHECK (std::abs (energyDb (lowStats.leftEnergy) - energyDb (drivenStats.leftEnergy)) > 0.2);
    CHECK (drivenPower.uiPowerReduction.load() > 0.001f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp stores the physical amp and complete pedalboard in plugin state")
{
    AmpSimProcessor source;
    setRealValue (source, "master", 0.83f);
    setRealValue (source, "power", 0.71f);
    setRealValue (source, "pedal1type", 3.0f);
    setRealValue (source, "pedal1where", 0.0f);
    setRealValue (source, "pedal1amount", 0.37f);
    setRealValue (source, "pedal1tone", 0.64f);
    setRealValue (source, "pedal1mix", 0.92f);
    setRealValue (source, "pedal1level", 2.3f);
    setRealValue (source, "pedal4type", 9.0f);
    setRealValue (source, "pedal4where", 1.0f);
    setRealValue (source, "pedal4amount", 0.58f);
    setRealValue (source, "pedal4tone", 0.41f);
    setRealValue (source, "pedal4mix", 0.26f);
    setRealValue (source, "pedal4level", -3.2f);

    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    AmpSimProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : std::array<std::pair<const char*, float>, 14> {{
             { "master", 0.83f }, { "power", 0.71f },
             { "pedal1type", 3.0f }, { "pedal1where", 0.0f },
             { "pedal1amount", 0.37f }, { "pedal1tone", 0.64f },
             { "pedal1mix", 0.92f }, { "pedal1level", 2.3f },
             { "pedal4type", 9.0f }, { "pedal4where", 1.0f },
             { "pedal4amount", 0.58f }, { "pedal4tone", 0.41f },
             { "pedal4mix", 0.26f }, { "pedal4level", -3.2f }
         }})
    {
        const auto* value = restored.getState().getRawParameterValue (expected.first);
        REQUIRE (value != nullptr);
        CHECK (std::abs (value->load() - expected.second) < 0.0011f);
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp boost tightens lows and sag compresses sustained drive")
{
    auto renderConfigured = [] (float frequency, float boost, float sag)
    {
        auto processor = std::make_unique<AmpSimProcessor>();
        processor->setCurrentProgram (8); // direct, otherwise neutral
        setRealValue (*processor, "channel", 2.0f);
        setRealValue (*processor, "drive", 24.0f);
        setRealValue (*processor, "boost", boost);
        setRealValue (*processor, "sag", sag);
        processor->prepareToPlay (48000.0, 128);
        const auto stats = processTone (*processor, 48000.0, 24000, 0.10f,
                                        false, frequency);
        return std::pair { stats, processor->uiSagReduction.load() };
    };

    const auto lowDry = renderConfigured (100.0f, 0.0f, 0.0f);
    const auto highDry = renderConfigured (1800.0f, 0.0f, 0.0f);
    const auto lowBoost = renderConfigured (100.0f, 0.85f, 0.0f);
    const auto highBoost = renderConfigured (1800.0f, 0.85f, 0.0f);
    const double dryRatio = highDry.first.leftEnergy / lowDry.first.leftEnergy;
    const double boostedRatio = highBoost.first.leftEnergy / lowBoost.first.leftEnergy;
    CHECK (boostedRatio > dryRatio * 1.5);

    const auto noSag = renderConfigured (220.0f, 0.25f, 0.0f);
    const auto fullSag = renderConfigured (220.0f, 0.25f, 1.0f);
    CHECK (fullSag.first.leftEnergy < noSag.first.leftEnergy * 0.9);
    CHECK (fullSag.second > 0.02f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp room mic adds bounded stereo early reflections and reports its tail")
{
    AmpSimProcessor dry, room;
    for (auto* processor : { &dry, &room })
    {
        processor->setCurrentProgram (8);
        processor->prepareToPlay (48000.0, 128);
    }
    setRealValue (room, "room", 1.0f);
    const auto dryStats = processTone (dry, 48000.0, 24000, 0.1f, true);
    const auto roomStats = processTone (room, 48000.0, 24000, 0.1f, true);
    CHECK (roomStats.finite);
    CHECK (roomStats.rightEnergy > dryStats.rightEnergy * 1000.0);
    CHECK (roomStats.rightEnergy < roomStats.leftEnergy * 0.1);
    CHECK (room.getTailLengthSeconds() >= 3.0);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp pedal footswitch and zero mix are true bypasses including pedal level")
{
    const auto input = testSignal();
    for (int type = 1; type <= 9; ++type)
    {
        AmpSimProcessor reference, disabled, dry;
        for (auto* p : { &reference, &disabled, &dry }) p->setCurrentProgram (8);
        for (auto* p : { &disabled, &dry })
        {
            setRealValue (*p, "pedal1type", (float) type);
            setRealValue (*p, "pedal1level", 9.0f);
        }
        setRealValue (disabled, "pedal1enabled", 0.0f);
        setRealValue (dry, "pedal1mix", 0.0f);
        for (auto* p : { &reference, &disabled, &dry }) p->prepareToPlay (48000, 128);
        const auto expected = renderSignal (reference, input);
        INFO ("pedal " << type);
        CHECK (maximumDifference (expected, renderSignal (disabled, input)) < 1.0e-7f);
        CHECK (maximumDifference (expected, renderSignal (dry, input)) < 1.0e-7f);
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp renders oversized and irregular host blocks consistently in mono and stereo")
{
    for (const int channels : { 1, 2 })
    {
        AmpSimProcessor regular, irregular;
        for (auto* p : { &regular, &irregular })
        {
            if (channels == 1)
            {
                auto buses = p->getBusesLayout();
                buses.inputBuses.set (0, juce::AudioChannelSet::mono());
                buses.outputBuses.set (0, juce::AudioChannelSet::mono());
                REQUIRE (p->setBusesLayout (buses));
            }
            p->setCurrentProgram (32);
            p->prepareToPlay (48000, 128);
        }
        const auto input = testSignal (channels);
        const auto expected = renderSignal (regular, input);
        const auto actual = renderSignal (irregular, input, { 1, 19, 511, 64, 7, 2003 });
        CHECK (maximumDifference (expected, actual) < 2.0e-5f);
    }
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp zero master is silent and disabled gate preserves very quiet picking")
{
    AmpSimProcessor muted, quiet;
    for (auto* p : { &muted, &quiet }) p->setCurrentProgram (8);
    setRealValue (muted, "master", 0.0f);
    setRealValue (quiet, "gate", -80.0f);
    for (auto* p : { &muted, &quiet }) p->prepareToPlay (48000, 128);
    CHECK (processTone (muted, 48000, 12000, .1f).peak < 1.0e-7f);
    CHECK (processTone (quiet, 48000, 12000, 1.0e-5f).leftEnergy > 1.0e-12);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp tight metal gate closes pickup noise while preserving loop delay tails")
{
    auto input = testSignal (2, 24000);
    for (int ch = 0; ch < 2; ++ch)
        input.applyGain (ch, 2400, input.getNumSamples() - 2400, .003f);
    AmpSimProcessor open, tight, delay;
    for (auto* p : { &open, &tight, &delay })
    {
        p->setCurrentProgram (32);
        setRealValue (*p, "gate", -44.0f);
        setRealValue (*p, "gatehold", 3.0f);
        setRealValue (*p, "gaterelease", 12.0f);
        setRealValue (*p, "room", 0.0f);
    }
    setRealValue (open, "gate", -80.0f);
    setRealValue (delay, "pedal4type", 9.0f);
    setRealValue (delay, "pedal4where", 1.0f);
    setRealValue (delay, "pedal4amount", .25f);
    setRealValue (delay, "pedal4mix", .5f);
    for (auto* p : { &open, &tight, &delay }) p->prepareToPlay (48000, 128);
    const auto openAudio = renderSignal (open, input);
    const auto tightAudio = renderSignal (tight, input);
    const auto delayAudio = renderSignal (delay, input);
    const double openRms = openAudio.getRMSLevel (0, 12000, 12000);
    const double tightRms = tightAudio.getRMSLevel (0, 12000, 12000);
    INFO ("noise suppression dB " << energyDb (tightRms * tightRms / (openRms * openRms)));
    CHECK (tightRms < openRms * .01);
    CHECK (tightAudio.getMagnitude (0, 0, 2400) > .005f);
    CHECK (delayAudio.getRMSLevel (0, 6000, 18000) > tightAudio.getRMSLevel (0, 6000, 18000) * 10.0f);
    CHECK (tight.uiGateGain.load() < .001f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp embeds exact cabinet audio and restores the rig without its source file")
{
    const juce::TemporaryFile file (".wav");
    writeTestIR (file.getFile());
    AmpSimProcessor source;
    source.setCurrentProgram (40);
    REQUIRE (source.loadCabinetIR (file.getFile()).wasOk());
    const auto name = source.getCabinetIRName();
    juce::MemoryBlock saved;
    source.getStateInformation (saved);
    REQUIRE (file.getFile().deleteFile());
    AmpSimProcessor restored;
    restored.setCurrentProgram (0);
    restored.setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (restored.getCurrentProgram() == 40);
    CHECK (restored.getCabinetIRName() == name);
    CHECK (restored.apvts.getRawParameterValue ("cabsource")->load() == 1.0f);
    for (auto* p : { &source, &restored }) p->prepareToPlay (48000, 128);
    const auto input = testSignal();
    const auto reference = renderSignal (source, input);
    CHECK (maximumDifference (reference, renderSignal (restored, input)) < 1.0e-7f);
    AmpSimProcessor modeled;
    modeled.setCurrentProgram (40);
    modeled.prepareToPlay (48000, 128);
    CHECK (maximumDifference (reference, renderSignal (modeled, input)) > .001f);

    const juce::TemporaryFile silent (".wav");
    writeTestIR (silent.getFile(), true);
    CHECK (restored.loadCabinetIR (silent.getFile()).failed());
    CHECK (restored.getCabinetIRName() == name);

    auto invalid = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
    REQUIRE (invalid != nullptr);
    invalid->getChildByName ("PARAM")->setAttribute ("value", "1e300");
    juce::MemoryBlock invalidState;
    juce::AudioProcessor::copyXmlToBinary (*invalid, invalidState);
    restored.setStateInformation (invalidState.getData(), (int) invalidState.getSize());
    CHECK (restored.getCurrentProgram() == 40);
    CHECK (restored.getCabinetIRName() == name);
}

TEST_CASE_METHOD (AmpJuceFixture, "Legacy Amp states restore defaults for added controls instead of inheriting the previous rig")
{
    AmpSimProcessor source, restored;
    source.setCurrentProgram (3);
    auto legacy = source.apvts.copyState().createXml();
    for (const char* id : { "tight", "cabsource", "pedal1enabled" })
        for (auto* child : legacy->getChildIterator())
            if (child->getStringAttribute ("id") == id) { legacy->removeChildElement (child, true); break; }
    juce::MemoryBlock data;
    juce::AudioProcessor::copyXmlToBinary (*legacy, data);
    restored.setCurrentProgram (40);
    setRealValue (restored, "pedal1enabled", 0.0f);
    restored.setStateInformation (data.getData(), (int) data.getSize());
    CHECK (restored.apvts.getRawParameterValue ("tight")->load() == 0.0f);
    CHECK (restored.apvts.getRawParameterValue ("cabsource")->load() == 0.0f);
    CHECK (restored.apvts.getRawParameterValue ("pedal1enabled")->load() == 1.0f);
    CHECK (restored.getCurrentProgram() == 0); // legacy states never stored a program index
    CHECK (std::abs (restored.apvts.getRawParameterValue ("drive")->load()
                    - source.apvts.getRawParameterValue ("drive")->load()) < 1.0e-6f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Embedded sample state preserves float headroom and rejects over-budget cabinet decodes")
{
    auto audio = testSignal (2, 128);
    audio.setSample (0, 0, 1.2345678f);
    audio.setSample (1, 3, -1.8765432f);
    audio.setSample (0, 5, 1.0e-9f);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto encoded = encodeAudioBase64 (audio, 48000);
    const auto decoded = decodeAudioBase64 (formats, encoded);
    REQUIRE (decoded.buffer != nullptr);
    CHECK (maximumDifference (audio, *decoded.buffer) == 0.0f);
    CHECK (decodeAudioBase64 (formats, encoded, .001, 2).buffer == nullptr);
    CHECK (decodeAudioBase64 (formats, encoded, 1.0, 1).buffer == nullptr);
    CHECK (decodeAudioBase64 (formats, encoded, 1.0, 2, 44100).buffer == nullptr);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp extreme gain and every pedal remain finite at production sample rates")
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (int type = 1; type <= 9; ++type)
        {
            AmpSimProcessor p;
            p.setCurrentProgram (43);
            for (const auto* id : { "drive", "input", "master", "power", "presence", "resonance", "level" })
                p.apvts.getParameter (id)->setValueNotifyingHost (1.0f);
            setRealValue (p, "gate", -80);
            for (int slot = 1; slot <= 4; ++slot)
            {
                const auto prefix = "pedal" + juce::String (slot);
                setRealValue (p, (prefix + "type").toRawUTF8(), (float) type);
                for (const char* suffix : { "amount", "tone", "mix", "level" })
                    p.apvts.getParameter (prefix + suffix)->setValueNotifyingHost (1.0f);
            }
            p.prepareToPlay (rate, 128);
            const auto result = processTone (p, rate, (int) (rate * .10), 2.0f);
            INFO ("rate=" << rate << " pedal=" << type);
            CHECK (result.finite);
            CHECK (result.peak <= 1.000001f);
        }
}

TEST_CASE_METHOD (AmpJuceFixture, "Invalid upstream Amp input cannot poison the next audio blocks")
{
    AmpSimProcessor p;
    p.setCurrentProgram (32);
    p.prepareToPlay (48000, 128);
    auto input = testSignal();
    input.setSample (0, 1, std::numeric_limits<float>::quiet_NaN());
    input.setSample (1, 6, std::numeric_limits<float>::infinity());
    input.setSample (0, 9, std::numeric_limits<float>::max());
    const auto audio = renderSignal (p, input);
    bool finite = true;
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        for (int i = 0; i < audio.getNumSamples(); ++i) finite &= std::isfinite (audio.getSample (ch, i));
    CHECK (finite);
    CHECK (audio.getRMSLevel (0, 6000, 6000) > .001f);
}

TEST_CASE_METHOD (AmpJuceFixture, "Amp 512-tap cabinets shape fizz, triode is asymmetric with zero DC, and FDN reverb isolates dry L/R")
{
    // 1. Cabinet kernels: 512 taps, RMS normalized to ~0.88, distinct across cabs,
    //    and 4x12 Close attenuates >7 kHz fizz relative to 2-3 kHz presence.
    constexpr double rate = 48000.0;
    std::array<std::array<float, AmpSimProcessor::cabinetKernelSize>, 3> kernels {};
    auto magAt = [rate] (const std::array<float, AmpSimProcessor::cabinetKernelSize>& k, double hz)
    {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * juce::MathConstants<double>::pi * hz / rate;
        for (int n = 0; n < AmpSimProcessor::cabinetKernelSize; ++n)
        {
            re += (double) k[(size_t) n] * std::cos (w * n);
            im -= (double) k[(size_t) n] * std::sin (w * n);
        }
        return std::hypot (re, im);
    };
    for (int cab = 0; cab < 3; ++cab)
    {
        AmpSimProcessor::makeCabinetKernel (cab, 0, rate, kernels[(size_t) cab]);
        double energy = 0.0;
        for (float tap : kernels[(size_t) cab])
        {
            CHECK (std::isfinite (tap));
            energy += (double) tap * tap;
        }
        double midSum = 0.0;
        for (double hz : { 250.0, 500.0, 1000.0, 1800.0 })
            midSum += magAt (kernels[(size_t) cab], hz);
        CHECK (std::abs (midSum * 0.25 - 0.88) < 1.0e-3);
        CHECK (energy > 0.05);
        CHECK (energy < 2.0);
    }
    double diff01 = 0.0, diff12 = 0.0;
    for (int i = 0; i < AmpSimProcessor::cabinetKernelSize; ++i)
    {
        diff01 += std::abs (kernels[0][(size_t) i] - kernels[1][(size_t) i]);
        diff12 += std::abs (kernels[1][(size_t) i] - kernels[2][(size_t) i]);
    }
    CHECK (diff01 > 0.5);
    CHECK (diff12 > 0.5);

    auto magDb = [rate] (const std::array<float, AmpSimProcessor::cabinetKernelSize>& k, double hz)
    {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * juce::MathConstants<double>::pi * hz / rate;
        for (int n = 0; n < AmpSimProcessor::cabinetKernelSize; ++n)
        {
            re += (double) k[(size_t) n] * std::cos (w * n);
            im -= (double) k[(size_t) n] * std::sin (w * n);
        }
        return 20.0 * std::log10 (std::max (1.0e-9, std::hypot (re, im)));
    };
    const double midPres = 0.5 * (magDb (kernels[2], 2200.0) + magDb (kernels[2], 2700.0));
    const double fizzHigh = 0.5 * (magDb (kernels[2], 7500.0) + magDb (kernels[2], 9500.0));
    INFO ("4x12 midPres=" << midPres << " dB, fizzHigh=" << fizzHigh << " dB");
    CHECK (midPres > fizzHigh + 10.0);

    // 2. Triode waveshaper: exact zero DC at x==0, asymmetric for asym>0.
    CHECK (AmpSimProcessor::triodeShape (0.0f, 1.5f, 0.2f, 0.45f) == 0.0f);
    const float posOut = AmpSimProcessor::triodeShape (0.8f, 1.6f, 0.0f, 0.5f);
    const float negOut = AmpSimProcessor::triodeShape (-0.8f, 1.6f, 0.0f, 0.5f);
    CHECK (std::abs (std::abs (posOut) - std::abs (negOut)) > 0.03f);

    // 3. All four preamp channels produce distinct responses on the same input.
    std::array<double, 4> channelEnergies {};
    for (int ch = 0; ch < 4; ++ch)
    {
        AmpSimProcessor p;
        p.setCurrentProgram (8); // Direct (no cab)
        setRealValue (p, "channel", (float) ch);
        setRealValue (p, "drive", 18.0f);
        p.prepareToPlay (rate, 128);
        const auto s = processTone (p, rate, 12000, 0.12f, false, 330.0f);
        CHECK (s.finite);
        channelEnergies[(size_t) ch] = s.leftEnergy;
    }
    CHECK (std::abs (energyDb (channelEnergies[0]) - energyDb (channelEnergies[1])) > 0.2);
    CHECK (std::abs (energyDb (channelEnergies[1]) - energyDb (channelEnergies[2])) > 0.2);
    CHECK (std::abs (energyDb (channelEnergies[2]) - energyDb (channelEnergies[3])) > 0.2);

    // 4. FDN reverb produces stereo tail when > 0 and exact dry isolation when == 0.
    AmpSimProcessor dry, wet;
    for (auto* p : { &dry, &wet })
    {
        p->setCurrentProgram (8);
        p->prepareToPlay (rate, 128);
    }
    setRealValue (wet, "reverb", 0.5f);
    const auto dryStats = processTone (dry, rate, 24000, 0.12f, true);
    const auto wetStats = processTone (wet, rate, 24000, 0.12f, true);
    CHECK (dryStats.rightEnergy < 1.0e-10);
    CHECK (wetStats.finite);
    CHECK (wetStats.rightEnergy > 1.0e-4);
}
