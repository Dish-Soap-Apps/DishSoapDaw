#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "effects/duck/Duck.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    void set (DuckProcessor& p, const juce::String& id, float v)
    {
        auto* parameter = p.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (v));
    }
    struct Transport final : juce::AudioPlayHead
    {
        double ppq = 0, bpm = 120;
        bool playing = true, providePosition = true, provideTempo = true;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo position;
            if (providePosition) position.setPpqPosition (ppq);
            if (provideTempo) position.setBpm (bpm);
            position.setIsPlaying (playing);
            return position;
        }
    };
    void buses (juce::AudioProcessor& p, int mainChannels, int keyChannels)
    {
        auto layout = p.getBusesLayout();
        layout.inputBuses.set (0, juce::AudioChannelSet::canonicalChannelSet (mainChannels));
        layout.outputBuses.set (0, layout.inputBuses[0]);
        layout.inputBuses.set (1, juce::AudioChannelSet::canonicalChannelSet (keyChannels));
        REQUIRE (p.setBusesLayout (layout));
    }
    // Constant audible input makes the exact attenuation directly measurable.
    std::vector<float> render (juce::AudioProcessor& p, int samples, int block = 257,
                              float key = 0, Transport* transport = nullptr,
                              double sr = 48000, bool bypass = false)
    {
        std::vector<float> out;
        out.reserve ((size_t) samples);
        juce::MidiBuffer midi;
        const auto start = transport != nullptr ? transport->ppq : 0;
        for (int offset = 0; offset < samples; offset += block)
        {
            const int n = juce::jmin (block, samples - offset);
            juce::AudioBuffer<float> audio (juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), n);
            audio.clear();
            for (int ch = 0; ch < p.getMainBusNumOutputChannels(); ++ch)
                for (int i = 0; i < n; ++i) audio.setSample (ch, i, ch == 0 ? .5f : -.25f);
            // Right-only stereo key catches accidental left-channel-only detection.
            if (audio.getNumChannels() > p.getMainBusNumOutputChannels())
                for (int i = 0; i < n; ++i) audio.setSample (audio.getNumChannels() - 1, i, key);
            if (transport != nullptr)
                transport->ppq = start + (transport->playing ? (double) offset * transport->bpm / (60 * sr) : 0);
            if (bypass) p.processBlockBypassed (audio, midi); else p.processBlock (audio, midi);
            bool finite = true, linked = true, keyUntouched = true;
            for (int i = 0; i < n; ++i)
            {
                const auto x = audio.getSample (0, i);
                finite &= std::isfinite (x);
                if (p.getMainBusNumOutputChannels() == 2)
                    linked &= std::abs (audio.getSample (1, i) + .5f * x) < 1.0e-6f;
                if (audio.getNumChannels() > p.getMainBusNumOutputChannels())
                    keyUntouched &= std::abs (audio.getSample (audio.getNumChannels() - 1, i) - key) < 1.0e-8f;
                out.push_back (x);
            }
            REQUIRE (finite); REQUIRE (linked); REQUIRE (keyUntouched);
        }
        if (transport != nullptr && transport->playing) transport->ppq = start + (double) samples * transport->bpm / (60 * sr);
        return out;
    }
    float maximumDifference (const std::vector<float>& a, const std::vector<float>& b)
    {
        REQUIRE (a.size() == b.size());
        float error = 0;
        for (size_t i = 0; i < a.size(); ++i) error = std::max (error, std::abs (a[i] - b[i]));
        return error;
    }
}

TEST_CASE ("Duck negotiates independent mono and stereo keys", "[duck][buses]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p;
    for (int channels : { 1, 2 }) for (int key : { 0, 1, 2 })
    {
        buses (p, channels, key);
        p.prepareToPlay (48000, 64);
        CHECK (p.getLatencySamples() == 0);
        CHECK (p.getTailLengthSeconds() == Approx (0));
        render (p, 257, 257);
    }
    auto layout = p.getBusesLayout();
    layout.outputBuses.set (0, juce::AudioChannelSet::mono());
    CHECK_FALSE (p.checkBusesLayoutSupported (layout));
    layout = p.getBusesLayout();
    layout.inputBuses.set (1, juce::AudioChannelSet::create5point1());
    CHECK_FALSE (p.checkBusesLayoutSupported (layout));
}

TEST_CASE ("Duck external detection never silently falls back to the main signal", "[duck][sidechain]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p;
    set (p, "mode", 0); set (p, "attack", .1f); set (p, "release", 5);
    for (int channels : { 1, 2 }) for (int keyChannels : { 0, 1, 2 })
    {
        buses (p, channels, keyChannels);
        p.prepareToPlay (48000, 257);
        const auto silence = render (p, 2048);
        CHECK (silence.back() == .5f);
        CHECK (p.uiKeyConnected.load() == (keyChannels != 0));
        const auto keyed = render (p, 4800, 257, .5f);
        const float expected = keyChannels == 0 ? .5f : .5f * juce::Decibels::decibelsToGain (-12.0f);
        CHECK (keyed.back() == Approx (expected).margin (.0001));
        CHECK (render (p, 9600).back() == Approx (.5f).margin (.0001));
    }
    buses (p, 2, 0); set (p, "detector", 1); p.reset();
    CHECK (render (p, 4800).back() < .15f);
}

TEST_CASE ("Duck depth ratio parallel blend and key high-pass behave correctly", "[duck][sidechain]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p;
    buses (p, 2, 2);
    set (p, "mode", 0); set (p, "attack", .1f); set (p, "release", 5); set (p, "depth", 60);
    set (p, "knee", 0); set (p, "threshold", -24); set (p, "ratio", 4);
    p.prepareToPlay (48000, 257);
    CHECK (render (p, 4800, 257, 1).back() == Approx (.5f * juce::Decibels::decibelsToGain (-18.0f)).margin (.0001));
    set (p, "mix", 50); p.reset();
    CHECK (render (p, 4800, 257, 1).back() == Approx (.25f * (1 + juce::Decibels::decibelsToGain (-18.0f))).margin (.0001));
    for (const auto* id : { "mix", "depth", "ratio" })
    {
        set (p, "mix", 100); set (p, "depth", 60); set (p, "ratio", 4);
        set (p, id, juce::String (id) == "ratio" ? 1.0f : 0.0f); p.reset();
        CHECK (render (p, 2048, 257, 1).back() == .5f);
    }
    set (p, "depth", 12); set (p, "ratio", 4); set (p, "highpass", 1000); p.reset();
    // A DC key decays out of the detector; the audible DC signal is not filtered.
    CHECK (render (p, 24000, 257, 1).back() == Approx (.5f).margin (.0001));
}

TEST_CASE ("Duck hold and release recover without discontinuities", "[duck][sidechain]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p; buses (p, 2, 1);
    set (p, "mode", 0); set (p, "attack", .1f); set (p, "hold", 100); set (p, "release", 5);
    p.prepareToPlay (48000, 257);
    const auto peak = render (p, 2400, 257, 1).back();
    const auto release = render (p, 14400);
    CHECK (release[2400] == Approx (peak).margin (.0001));
    CHECK (release.back() == Approx (.5f).margin (.0001));
    float delta = 0;
    for (size_t i = 1; i < release.size(); ++i) delta = std::max (delta, std::abs (release[i] - release[i - 1]));
    CHECK (delta < .002f);
}

TEST_CASE ("Duck auto rhythm follows musical divisions without block-size drift", "[duck][timing]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    CHECK (DuckProcessor::beatsPerStep (3) == 1.0);
    CHECK (DuckProcessor::beatsPerStep (6) == .5);
    CHECK (DuckProcessor::beatsPerStep (9) == .25);
    for (int division : { 3, 6, 9, 7, 12 })
    {
        std::vector<float> reference;
        for (int block : { 2048, 1, 31, 257 })
        {
            DuckProcessor p; Transport transport;
            p.setPlayHead (&transport);
            set (p, "division", (float) division); set (p, "attack", 2); set (p, "release", 40);
            p.prepareToPlay (48000, 64); // Deliberately render larger-than-prepared callbacks too.
            auto audio = render (p, 30000, block, 0, &transport);
            CHECK (p.uiHostClock.load());
            if (reference.empty()) reference = audio;
            else CHECK (maximumDifference (reference, audio) < .00001f);
        }
        const int period = (int) std::round (DuckProcessor::beatsPerStep (division) * 24000);
        CHECK (*std::min_element (reference.begin(), reference.begin() + period) < .2f);
        // A fitted shape ends at the boundary; the 1 ms dezipper may leave a
        // small (<0.1 dB) recovery there, rather than hard-cutting to unity.
        CHECK (reference[(size_t) period - 1] == Approx (.5f).margin (.005));
        if (period * 2 < (int) reference.size())
            CHECK (reference[120] == Approx (reference[(size_t) period + 120]).margin (.0001));
    }
}

TEST_CASE ("Duck pattern lengths and all sixteen stored amounts survive recall", "[duck][pattern][state]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (int length = 1; length <= 16; ++length)
    {
        DuckProcessor p; Transport t;
        set (p, "mode", 2); set (p, "steps", (float) length); set (p, "division", 9);
        set (p, "attack", .1f); set (p, "hold", 60); set (p, "release", 5);
        for (int i = 0; i < 16; ++i) set (p, "step" + juce::String (i + 1), (float) (i * 6));
        juce::MemoryBlock state; p.getStateInformation (state);
        DuckProcessor restored; restored.setStateInformation (state.getData(), (int) state.getSize());
        for (auto* parameter : p.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
            REQUIRE (ranged != nullptr);
            CHECK (restored.apvts.getParameter (ranged->getParameterID())->getValue() == Approx (parameter->getValue()));
        }
        restored.setPlayHead (&t); restored.prepareToPlay (48000, 257);
        for (int i = -1; i <= length; ++i)
        {
            t.ppq = (double) i * .25 + .04; // steady held portion of each step, including negative PPQ
            restored.reset();
            const auto audio = render (restored, 480, 480, 0, &t);
            const int index = (i % length + length) % length;
            CHECK (audio.back() == Approx (.5f * juce::Decibels::decibelsToGain (-12.0f * (float) (index * 6) * .01f)).margin (.0001));
            CHECK (restored.uiStep.load() == index);
        }
    }
}

TEST_CASE ("Duck handles stopped transport manual tempo tempo changes and seeks", "[duck][timing]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p; Transport t;
    p.setPlayHead (&t); p.prepareToPlay (48000, 257);
    render (p, 1200, 257, 0, &t);
    t.playing = false;
    CHECK (render (p, 1200, 257, 0, &t).back() == Approx (.5f).margin (.0001));
    CHECK_FALSE (p.uiRunning.load());
    set (p, "clock", 1); p.reset();
    const auto manual = render (p, 2400, 257, 0, &t);
    CHECK (*std::min_element (manual.begin(), manual.end()) < .2f);
    CHECK_FALSE (p.uiHostClock.load());
    CHECK (p.uiRunning.load());
    p.setPlayHead (nullptr); set (p, "clock", 0); p.reset();
    CHECK (maximumDifference (manual, render (p, 2400)) < .00001f);
    p.setPlayHead (&t); t.playing = true;
    for (double bpm : { 60.0, 93.0, 173.5, 300.0 })
    {
        t.bpm = bpm; t.ppq = -.25; p.reset();
        auto beforeLoop = render (p, 4800, 257, 0, &t);
        t.ppq = -.25; p.reset();
        CHECK (maximumDifference (beforeLoop, render (p, 4800, 31, 0, &t)) < .00001f);
        CHECK (p.uiTempo.load() == Approx (bpm));
    }
    // Seek into the silent part of a different bar, without resetting DSP.
    t.ppq = 40.9; t.bpm = 120;
    CHECK (render (p, 480, 480, 0, &t).back() == Approx (.5f).margin (.0001));
    t.ppq = 0.02;
    CHECK (render (p, 480, 480, 0, &t).back() < .2f);
    t.bpm = std::numeric_limits<double>::infinity(); t.ppq = std::numeric_limits<double>::quiet_NaN();
    render (p, 480); // pass the deliberately malformed playhead values through unchanged
    CHECK_FALSE (p.uiHostClock.load()); CHECK (p.uiTempo.load() == Approx (120));
    t.ppq = 4; t.provideTempo = false;
    render (p, 480); CHECK_FALSE (p.uiHostClock.load());
}

TEST_CASE ("Duck bypass is smoothed and does not stop its clock", "[duck][bypass]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (bool host : { false, true })
    {
        DuckProcessor p, reference;
        p.prepareToPlay (48000, 257); reference.prepareToPlay (48000, 257);
        render (p, 1200); render (reference, 1200);
        if (! host) set (p, "bypass", 1);
        const auto off = render (p, 3000, 257, 0, nullptr, 48000, host);
        render (reference, 3000);
        CHECK (off.back() == .5f);
        float delta = 0;
        for (size_t i = 1; i < off.size(); ++i) delta = std::max (delta, std::abs (off[i] - off[i - 1]));
        CHECK (delta < .004f);
        set (p, "bypass", 0);
        const auto on = render (p, 1200);
        CHECK (on.back() == Approx (render (reference, 1200).back()).margin (.00001));
    }
}

TEST_CASE ("Duck presets reset the whole matrix and reproduce saved audio", "[duck][presets][state]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p;
    CHECK (p.getNumPrograms() == 12);
    for (int preset = 0; preset < p.getNumPrograms(); ++preset)
    {
        set (p, "step16", 99); set (p, "output", 12);
        p.setCurrentProgram (preset);
        CHECK (p.apvts.getRawParameterValue ("step16")->load() == Approx (0).margin (1.0e-6));
        CHECK (p.apvts.getRawParameterValue ("output")->load() == Approx (0).margin (1.0e-6));
        buses (p, 2, 2); p.prepareToPlay (48000, 257);
        const auto expected = render (p, 4800, 257, 1);
        juce::MemoryBlock state; p.getStateInformation (state);
        for (bool prepareFirst : { false, true })
        {
            DuckProcessor restored; buses (restored, 2, 2);
            if (prepareFirst) restored.prepareToPlay (48000, 257);
            restored.setStateInformation (state.getData(), (int) state.getSize());
            restored.prepareToPlay (48000, 257);
            CHECK (restored.getCurrentProgram() == preset);
            CHECK (maximumDifference (expected, render (restored, 4800, 31, 1)) < .00001f);
            restored.setStateInformation ("not state", 9);
            CHECK (restored.getCurrentProgram() == preset);
        }
    }
}

TEST_CASE ("Duck survives sample rates malformed samples and parameter automation", "[duck][robustness]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        DuckProcessor p; buses (p, 2, 2); p.prepareToPlay (rate, 64);
        for (int mode = 0; mode < 3; ++mode)
        {
            set (p, "mode", (float) mode); set (p, "division", 12); set (p, "highpass", 2000);
            set (p, "depth", 60); set (p, "attack", 100); set (p, "hold", 250); set (p, "release", 1500);
            const auto audio = render (p, (int) rate / 2, 4097, .8f, nullptr, rate);
            CHECK (*std::min_element (audio.begin(), audio.end()) >= 0);
            CHECK (*std::max_element (audio.begin(), audio.end()) <= .5f);
        }
        juce::AudioBuffer<float> b (4, 128); juce::MidiBuffer midi;
        for (float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                           std::numeric_limits<float>::max() })
        {
            for (int c = 0; c < 4; ++c) for (int i = 0; i < 128; ++i) b.setSample (c, i, bad);
            p.processBlock (b, midi);
            bool finite = true;
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 128; ++i) finite &= std::isfinite (b.getSample (c, i));
            CHECK (finite);
        }
        // Simulate hostile raw automation: callback must clamp before integer casts.
        for (const char* id : { "steps", "mode", "division", "depth" })
            p.apvts.getRawParameterValue (id)->store (std::numeric_limits<float>::max());
        render (p, 1024);
        p.setCurrentProgram (0); p.reset();
        CHECK (render (p, 1200).back() < .3f);
        juce::AudioBuffer<float> empty (4, 0); p.processBlock (empty, midi);
    }
}

TEST_CASE ("Duck built VST3 exposes and processes its real external key bus", "[duck][hosted]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    // TARGET_FILE_DIR is inside Contents/<arch> on non-Apple VST3 bundles, so
    // the CMake definition walks back to the bundle with "../..".  Normalize
    // that generated path before handing it to JUCE: its VST3 format first
    // checks the filename suffix and a literal trailing "/../.." does not look
    // like a .vst3 bundle even though the filesystem resolves it correctly.
    const auto vst3Path = juce::File (DISHSOAP_DUCK_VST3_PATH).getFullPathName();
    INFO (vst3Path);
    REQUIRE (juce::File (vst3Path).isDirectory());
    format.findAllTypesForFile (descriptions, vst3Path);
    REQUIRE (descriptions.size() == 1);
    juce::String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], 48000, 257, error);
    INFO (error); REQUIRE (instance != nullptr);
    REQUIRE (instance->getBusCount (true) == 2);
    instance->setCurrentProgram (6); // Kick Sidechain
    buses (*instance, 2, 2);
    instance->setRateAndBufferSizeDetails (48000, 257);
    instance->prepareToPlay (48000, 257);
    CHECK (render (*instance, 2400).back() == .5f);
    CHECK (render (*instance, 4800, 257, 1).back() < .08f);
    juce::MemoryBlock state; instance->getStateInformation (state);
    instance->setCurrentProgram (0);
    instance->setStateInformation (state.getData(), (int) state.getSize());
    CHECK (instance->getCurrentProgram() == 6);
    instance->releaseResources();
}

TEST_CASE ("Duck editor layouts and pattern controls remain usable", "[duck][editor]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    DuckProcessor p;
    set (p, "mode", 2); set (p, "steps", 7); set (p, "step7", 42);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    REQUIRE (editor != nullptr);
    int amounts = 0;
    for (auto* child : editor->getChildren())
    {
        if (child->getTitle().startsWith ("Step ") && child->getTitle().endsWith ("duck amount"))
        {
            ++amounts;
            if (child->getTitle() == "Step 7 duck amount")
            {
                auto* slider = dynamic_cast<juce::Slider*> (child);
                REQUIRE (slider != nullptr); CHECK (slider->getValue() == Approx (42));
                slider->setValue (75, juce::sendNotificationSync);
                CHECK (p.apvts.getRawParameterValue ("step7")->load() == Approx (75));
            }
        }
    }
    CHECK (amounts == 16);
    for (const auto size : { juce::Point<int> (1080, 700), juce::Point<int> (960, 650), juce::Point<int> (1440, 900) })
    {
        editor->setSize (size.x, size.y);
        for (auto* child : editor->getChildren())
            if (child->isVisible()) CHECK (editor->getLocalBounds().contains (child->getBounds()));
    }
}

TEST_CASE ("Duck review screenshots", "[.][duck-preview]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto directory = juce::File::getCurrentWorkingDirectory().getChildFile ("build/duck-review");
    REQUIRE (directory.createDirectory().wasOk());
    for (int mode = 0; mode < 3; ++mode) for (bool small : { false, true })
    {
        DuckProcessor p;
        if (mode == 2) p.setCurrentProgram (9);
        set (p, "mode", (float) mode);
        p.prepareToPlay (48000, 257); buses (p, 2, 2); render (p, 96000, 257, .5f);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        if (small) editor->setSize (960, 650);
        auto stream = directory.getChildFile ("duck-" + juce::String (mode) + (small ? "-small.png" : ".png")).createOutputStream();
        REQUIRE (stream != nullptr); stream->setPosition (0); stream->truncate();
        REQUIRE (juce::PNGImageFormat{}.writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), *stream));
    }
}
