#include <catch2/catch_test_macros.hpp>
#include "effects/convolution/Convolution.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>

namespace
{
    struct JuceFixture { juce::ScopedJuceInitialiser_GUI initialise; };

    void set (dishsoap::ConvolutionProcessor& p, const char* id, float value)
    {
        auto* parameter = p.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void writeIR (const juce::File& file, float polarity, bool singleTap = false)
    {
        juce::AudioBuffer<float> audio (1, 256);
        audio.clear();
        audio.setSample (0, 0, polarity * .8f);
        if (! singleTap) audio.setSample (0, 7, polarity * .1f);
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (48000).withNumChannels (1).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }

    float constantBlock (dishsoap::ConvolutionProcessor& p, int samples = 128)
    {
        juce::AudioBuffer<float> block (2, samples);
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (block.getWritePointer (ch), .2f, samples);
        juce::MidiBuffer midi;
        p.processBlock (block, midi);
        return block.getSample (0, samples - 1);
    }
}

TEST_CASE_METHOD (JuceFixture, "Unloaded convolution is an exact dry pass through even in an oversized block")
{
    dishsoap::ConvolutionProcessor p;
    REQUIRE (p.loadImpulseResponse ({}).wasOk());
    p.prepareToPlay (48000, 64);
    CHECK_FALSE (p.hasImpulseResponse());
    CHECK (std::abs (constantBlock (p, 4097) - .2f) < 1.0e-7f);
}

TEST_CASE_METHOD (JuceFixture, "Convolution prepares its IR before the first audio block and rejects invalid replacement files")
{
    const juce::TemporaryFile file (".wav");
    writeIR (file.getFile(), -1);
    dishsoap::ConvolutionProcessor p;
    set (p, "mix", 1);
    REQUIRE (p.loadImpulseResponse (file.getFile()).wasOk());
    p.prepareToPlay (48000, 128);
    CHECK (constantBlock (p) < -.01f);
    CHECK (p.loadImpulseResponse (file.getFile().getSiblingFile ("missing-audit-ir.wav")).failed());
    CHECK (p.hasImpulseResponse());
    CHECK (constantBlock (p) < -.01f);
    REQUIRE (p.loadImpulseResponse ({}).wasOk());
    CHECK_FALSE (p.hasImpulseResponse());
    CHECK (std::abs (constantBlock (p, 4096) - .2f) < 1.0e-6f);
}

TEST_CASE_METHOD (JuceFixture, "Convolution portable state replaces an active response while playback remains prepared")
{
    const juce::TemporaryFile positive (".wav"), negative (".wav");
    writeIR (positive.getFile(), 1);
    writeIR (negative.getFile(), -1);
    dishsoap::ConvolutionProcessor source, active;
    source.setCurrentProgram (4);
    for (auto* p : { &source, &active })
    {
        set (*p, "mix", 1); set (*p, "predelay", 0);
        set (*p, "wethp", 20); set (*p, "wetlp", 20000); set (*p, "level", 0);
    }
    REQUIRE (source.loadImpulseResponse (negative.getFile()).wasOk());
    REQUIRE (active.loadImpulseResponse (positive.getFile()).wasOk());
    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (negative.getFile().deleteFile());
    active.prepareToPlay (48000, 128);
    CHECK (constantBlock (active) > .01f);
    active.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (active.getCurrentProgram() == 4);
    float last = 0;
    for (int block = 0; block < 200; ++block)
    {
        last = constantBlock (active);
        REQUIRE (std::isfinite (last));
        juce::Thread::sleep (1); // let JUCE's IR builder run; never sleeps in DSP
    }
    CHECK (last < -.01f);

    dishsoap::ConvolutionProcessor fresh;
    fresh.setStateInformation (state.getData(), (int) state.getSize());
    fresh.prepareToPlay (48000, 128);
    CHECK (std::abs (constantBlock (fresh) - last) < 1.0e-6f);

    dishsoap::ConvolutionProcessor empty;
    REQUIRE (empty.loadImpulseResponse ({}).wasOk());
    empty.getStateInformation (state);
    active.setStateInformation (state.getData(), (int) state.getSize());
    CHECK_FALSE (active.hasImpulseResponse());
    CHECK (std::abs (constantBlock (active, 4096) - .2f) < 1.0e-6f);
}

TEST_CASE_METHOD (JuceFixture, "Convolution irregular block sizes preserve predelay timing")
{
    const juce::TemporaryFile file (".wav");
    writeIR (file.getFile(), 1);
    dishsoap::ConvolutionProcessor regular, irregular;
    for (auto* p : { &regular, &irregular })
    {
        REQUIRE (p->loadImpulseResponse (file.getFile()).wasOk());
        set (*p, "predelay", 12); set (*p, "mix", 1);
        p->prepareToPlay (48000, 128);
    }
    auto render = [] (dishsoap::ConvolutionProcessor& p, int blockSize)
    {
        juce::AudioBuffer<float> audio (2, 8192);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (ch, i, .2f * (float) std::sin (i * .027));
        juce::MidiBuffer midi;
        for (int start = 0; start < audio.getNumSamples(); start += blockSize)
        {
            juce::AudioBuffer<float> view (audio.getArrayOfWritePointers(), 2, start,
                std::min (blockSize, audio.getNumSamples() - start));
            p.processBlock (view, midi);
        }
        return audio;
    };
    const auto a = render (regular, 128), b = render (irregular, 1031);
    float error = 0;
    for (int i = 0; i < a.getNumSamples(); ++i)
        error = std::max (error, std::abs (a.getSample (0, i) - b.getSample (0, i)));
    CHECK (error < 1.0e-6f);
}

TEST_CASE_METHOD (JuceFixture, "Convolution accepts an IR that trims to a single active sample")
{
    const juce::TemporaryFile file (".wav");
    writeIR (file.getFile(), 1, true);
    dishsoap::ConvolutionProcessor p;
    REQUIRE (p.loadImpulseResponse (file.getFile()).wasOk());
    set (p, "mix", 1);
    p.prepareToPlay (48000, 128);
    const float output = constantBlock (p);
    CHECK (output > .001f);
    CHECK (output < .1f); // normalized IR, not the .2 dry fallback
}
TEST_CASE_METHOD (JuceFixture, "Generated convolution starters are audible portable responses", "[starter]")
{
    for (int program = 5; program < 9; ++program)
    {
        dishsoap::ConvolutionProcessor processor;
        REQUIRE (processor.getNumPrograms() == 9);
        processor.setCurrentProgram (program);
        REQUIRE (processor.hasImpulseResponse());
        REQUIRE (processor.currentIrName().contains ("built in"));
        juce::MemoryBlock state; processor.getStateInformation (state);
        REQUIRE (state.getSize() > 10000);
        dishsoap::ConvolutionProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());
        REQUIRE (restored.hasImpulseResponse());
        REQUIRE (restored.currentIrName() == processor.currentIrName());
        set (restored, "mix", 1);
        restored.prepareToPlay (48000, 128);
        float peak = 0;
        for (int block = 0; block < 1000; ++block)
        {
            juce::AudioBuffer<float> audio (2, 128); audio.clear();
            if (block == 0) { audio.setSample (0, 0, .5f); audio.setSample (1, 0, .5f); }
            juce::MidiBuffer midi; restored.processBlock (audio, midi);
            peak = std::max (peak, audio.getMagnitude (0, 128));
        }
        REQUIRE (peak > 1e-5f);
        REQUIRE (std::isfinite (peak));
    }
}
#include "PluginPreview.h"
TEST_CASE ("Convolution generated IR name editor preview", "[.convolution-preview]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ConvolutionProcessor processor;
    processor.setCurrentProgram (6);
    processor.prepareToPlay (48000, 128);
    savePluginPreview (processor, "convolution-generated-ir");
}
