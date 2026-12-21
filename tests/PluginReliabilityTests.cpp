#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/PluginBase.h"
#include "dsp/Reverb.h"
#include "effects/distortion/Distortion.h"
#include "effects/compressor/Compressor.h"
#include "effects/limiter/Limiter.h"
#include "effects/gate/Gate.h"
#include "effects/tapemachine/TapeMachine.h"
#include "effects/spectralmelt/SpectralMelt.h"
#include "effects/flanger/Flanger.h"
#include "effects/rotary/Rotary.h"
#include "effects/harmonizer/Harmonizer.h"
#include "instruments/drumsynth/DrumSynth.h"
#include <functional>
#include "effects/bitcrush/BitCrush.h"
#include "effects/chorus/Chorus.h"
#include "effects/ringmod/RingMod.h"
#include "effects/phaser/Phaser.h"
#include "effects/imager/Imager.h"
#include "effects/deesser/DeEsser.h"
#include "effects/reverb/Reverb.h"
#include "effects/multiband/Multiband.h"
#include "effects/granulator/Granulator.h"
#include "effects/radio/Radio.h"
#include "effects/vocoder/Vocoder.h"
#include "effects/delay/Delay.h"
#include "effects/delay/DelayEditor.h"
#include "effects/pingpong/PingPong.h"
#include "effects/tapedelay/TapeDelay.h"
#include "effects/transient/Transient.h"
#include "effects/tremolo/Tremolo.h"
#include "core/PluginUI.h"
#include "PluginPanicChecks.h"

namespace
{
    using Factory = std::function<std::unique_ptr<dishsoap::PluginBase>()>;
    const std::array<Factory, 9> latencyEffects {{
        [] { return std::make_unique<dishsoap::DistortionProcessor>(); },
        [] { return std::make_unique<dishsoap::CompressorProcessor>(); },
        [] { return std::make_unique<dishsoap::LimiterProcessor>(); },
        [] { return std::make_unique<dishsoap::GateProcessor>(); },
        [] { return std::make_unique<dishsoap::TapeMachineProcessor>(); },
        [] { return std::make_unique<dishsoap::SpectralMeltProcessor>(); },
        [] { return std::make_unique<dishsoap::FlangerProcessor>(); },
        [] { return std::make_unique<dishsoap::RotaryProcessor>(); },
        [] { return std::make_unique<dishsoap::HarmonizerProcessor>(); }
    }};
}

TEST_CASE ("Host bypass preserves each effect's advertised latency", "[reliability][bypass]")
{
    for (auto& make : latencyEffects)
        for (const double rate : { 44100.0, 48000.0, 96000.0 })
            for (const int channels : { 1, 2 })
            {
                auto processor = make();
                INFO (processor->getName().toStdString() << " " << rate << " Hz, " << channels << " channels");
                auto layout = processor->getBusesLayout();
                layout.inputBuses.set (0, channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
                layout.outputBuses.set (0, layout.inputBuses[0]);
                REQUIRE (processor->setBusesLayout (layout));
                processor->prepareToPlay (rate, 128);
                const int latency = processor->getLatencySamples();
                REQUIRE (latency > 0);
                int position = 0;
                for (int block = 0; position < latency + 512; ++block)
                {
                    const int count = block % 2 == 0 ? 67 : 257; // includes an oversized callback
                    juce::AudioBuffer<float> audio (channels, count);
                    audio.clear();
                    if (position == 0) for (int ch = 0; ch < channels; ++ch) audio.setSample (ch, 0, .25f * (float) (ch + 1));
                    juce::MidiBuffer midi;
                    processor->processBlockBypassed (audio, midi);
                    for (int ch = 0; ch < channels; ++ch)
                        for (int i = 0; i < count; ++i)
                            REQUIRE (audio.getSample (ch, i) == (position + i == latency ? .25f * (float) (ch + 1) : 0.0f));
                    position += count;
                }
            }
}

TEST_CASE ("Bypass history stays warm and transitions are smooth", "[reliability][bypass]")
{
    dishsoap::dsp::LatencyMatchedBypass bypass;
    bypass.prepare (48000, 64, 31);
    auto wet = [] (juce::AudioBuffer<float>& audio) { audio.applyGain (2.0f); };
    float previous = .4f;
    for (int block = 0; block < 30; ++block)
    {
        juce::AudioBuffer<float> audio (2, 64);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 64; ++i) audio.setSample (ch, i, .2f);
        bypass.process (audio, block >= 10 && block < 20, wet);
        for (int i = 0; i < 64; ++i)
        {
            const float sample = audio.getSample (0, i);
            REQUIRE (std::abs (sample - previous) < .002f);
            previous = sample;
        }
        if (block == 19) REQUIRE (previous == Catch::Approx (.2f));
    }
    REQUIRE (previous == Catch::Approx (.4f));
}

TEST_CASE ("DrumSynth mono equals a stereo downmix without doubled gain", "[reliability][drumsynth]")
{
    for (float pan : { -1.0f, 0.0f, 1.0f })
    {
        dishsoap::DrumSynthProcessor mono, stereo;
        auto layout = mono.getBusesLayout();
        layout.outputBuses.set (0, juce::AudioChannelSet::mono());
        REQUIRE (mono.setBusesLayout (layout));
        for (auto* p : { &mono, &stereo })
        {
            for (const char* id : { "kickpan", "snarepan", "hatpan", "tompan", "clappan", "clickpan" })
            {
                auto* parameter = p->apvts.getParameter (id);
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (pan));
            }
            p->prepareToPlay (48000, 256);
        }
        for (int block = 0; block < 100; ++block)
        {
            juce::AudioBuffer<float> a (1, 256), b (2, 256);
            juce::MidiBuffer ma, mb;
            if (block == 0)
                for (const int note : { 36, 38, 42, 46, 39, 41, 45, 48, 37 })
                { ma.addEvent (juce::MidiMessage::noteOn (1, note, .8f), 0); mb.addEvent (juce::MidiMessage::noteOn (1, note, .8f), 0); }
            mono.processBlock (a, ma); stereo.processBlock (b, mb);
            for (int i = 0; i < 256; ++i)
                REQUIRE (a.getSample (0, i) == Catch::Approx (.5f * (b.getSample (0, i) + b.getSample (1, i))).margin (1.0e-7f));
        }
    }
}

TEST_CASE ("Zero pre-delay ages out old audio before it is re-enabled", "[reliability][reverb]")
{
    dishsoap::dsp::Reverb reverb;
    reverb.prepare (48000);
    reverb.setParams (0, 0, 1, 1);
    reverb.setPredelaySamples (480);
    for (int i = 0; i < 64; ++i) { float l = i == 0 ? .8f : 0, r = l; reverb.process (l, r); }
    reverb.setPredelaySamples (0);
    for (int i = 0; i < 264000; ++i) { float l = 0, r = 0; reverb.process (l, r); }
    reverb.setPredelaySamples (480);
    float peak = 0;
    for (int i = 0; i < 48000; ++i)
    { float l = 0, r = 0; reverb.process (l, r); peak = std::max (peak, std::max (std::abs (l), std::abs (r))); }
    REQUIRE (peak < 1.0e-8f);
}
TEST_CASE ("Damaged upstream samples cannot poison persistent effect state", "[reliability][finite]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::array<Factory, 13> effects {{
        [] { return std::make_unique<dishsoap::DistortionProcessor>(); },
        [] { return std::make_unique<dishsoap::BitCrushProcessor>(); },
        [] { return std::make_unique<dishsoap::ChorusProcessor>(); },
        [] { return std::make_unique<dishsoap::RingModProcessor>(); },
        [] { return std::make_unique<dishsoap::PhaserProcessor>(); },
        [] { return std::make_unique<dishsoap::ImagerProcessor>(); },
        [] { return std::make_unique<dishsoap::DeEsserProcessor>(); },
        [] { return std::make_unique<dishsoap::ReverbProcessor>(); },
        [] { return std::make_unique<dishsoap::MultibandProcessor>(); },
        [] { return std::make_unique<dishsoap::GranulatorProcessor>(); },
        [] { return std::make_unique<dishsoap::RadioProcessor>(); },
        [] { return std::make_unique<dishsoap::VocoderProcessor>(); },
        [] { return std::make_unique<dishsoap::HarmonizerProcessor>(); },
    }};
    for (const auto& make : effects)
    {
        auto processor = make();
        INFO (processor->getName().toStdString());
        processor->prepareToPlay (48000, 128);
        for (int block = 0; block < 150; ++block)
        {
            juce::AudioBuffer<float> audio (2, 128);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 128; ++i) audio.setSample (ch, i, .1f * std::sin ((float) (block * 128 + i) * .03f));
            if (block == 10)
            {
                audio.setSample (0, 37, std::numeric_limits<float>::quiet_NaN());
                audio.setSample (1, 81, std::numeric_limits<float>::infinity());
            }
            juce::MidiBuffer midi; processor->processBlock (audio, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 128; ++i) REQUIRE (std::isfinite (audio.getSample (ch, i)));
        }
    }
}

TEST_CASE ("Feedback delays report repeats and retain the longest in-flight tail", "[reliability][tail]")
{
    const std::array<Factory, 3> delays {{
        [] { return std::make_unique<dishsoap::DelayProcessor>(); },
        [] { return std::make_unique<dishsoap::PingPongProcessor>(); },
        [] { return std::make_unique<dishsoap::TapeDelayProcessor>(); }
    }};
    for (const auto& make : delays)
    {
        auto processor = make();
        INFO (processor->getName().toStdString());
        if (auto* age = processor->apvts.getParameter ("age")) age->setValueNotifyingHost (0);
        const double initial = processor->getTailLengthSeconds();
        REQUIRE (initial > 2);
        auto* feedback = processor->apvts.getParameter ("feedback");
        REQUIRE (feedback != nullptr);
        feedback->setValueNotifyingHost (.95f);
        processor->prepareToPlay (48000, 128);
        juce::AudioBuffer<float> audio (2, 128); audio.clear(); juce::MidiBuffer midi;
        processor->processBlock (audio, midi);
        const double longTail = processor->getTailLengthSeconds();
        REQUIRE (longTail > initial);
        feedback->setValueNotifyingHost (0);
        REQUIRE (processor->getTailLengthSeconds() >= longTail);
    }
}

TEST_CASE ("Tape Delay hiss rides on the signal and dies away with the echoes", "[reliability][tail]")
{
    constexpr double rate = 48000.0;
    constexpr int block = 480;
    // Renders `seconds` of a 220 Hz tone (or silence) and returns the peak and
    // the RMS of the output.
    const auto render = [&] (dishsoap::TapeDelayProcessor& tape, double seconds, bool tone)
    {
        double phase = 0.0;
        float peak = 0.0f;
        double energy = 0.0;
        juce::int64 count = 0;
        juce::AudioBuffer<float> audio (2, block);
        juce::MidiBuffer midi;
        for (int done = 0; done < (int) (seconds * rate); done += block)
        {
            for (int i = 0; i < block; ++i)
            {
                const float x = tone ? 0.3f * (float) std::sin (phase) : 0.0f;
                phase += juce::MathConstants<double>::twoPi * 220.0 / rate;
                audio.setSample (0, i, x);
                audio.setSample (1, i, x);
            }
            tape.processBlock (audio, midi);
            peak = juce::jmax (peak, audio.getMagnitude (0, block));
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    energy += (double) audio.getSample (ch, i) * audio.getSample (ch, i);
            count += 2 * block;
        }
        return std::pair<float, double> { peak, std::sqrt (energy / (double) std::max<juce::int64> (1, count)) };
    };
    const auto prepare = [&] (dishsoap::TapeDelayProcessor& tape, float age)
    {
        tape.apvts.getParameter ("age")->setValueNotifyingHost (age);
        tape.setPlayConfigDetails (2, 2, rate, block);
        tape.prepareToPlay (rate, block);
    };

    dishsoap::TapeDelayProcessor tape;
    prepare (tape, 0.5f);
    // A finite tail, so an export's automatic tail can end.
    REQUIRE (std::isfinite (tape.getTailLengthSeconds()));

    // Nothing on the tape: no hiss at all.
    CHECK (render (tape, 2.0, false).first == 0.0f);

    // While the tape carries a signal the hiss is there (same input and
    // history; only Age differs)...
    dishsoap::TapeDelayProcessor clean;
    prepare (clean, 0.0f);
    render (clean, 2.0, false);
    const auto withAge = render (tape, 1.0, true);
    const auto noAge = render (clean, 1.0, true);
    CHECK (withAge.second != noAge.second);

    // ...and once the input stops it fades with the echoes: after the reported
    // tail the output is below -100 dBFS, where the automatic export tail
    // (-66 dBFS) long since stopped.
    const double tail = tape.getTailLengthSeconds();
    render (tape, tail, false);
    CHECK (render (tape, 0.5, false).first < 1.0e-5f);   // -100 dBFS
}

TEST_CASE ("DrumSynth hard panic is sample accurate", "[reliability][panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DrumSynthProcessor processor;
    checkHardMidiPanic (processor, 36);
}

TEST_CASE ("New dynamics presets preserve original indices and valid complete recall", "[reliability][presets]")
{
    dishsoap::DeEsserProcessor deesser;
    dishsoap::MultibandProcessor multiband;
    REQUIRE (deesser.getNumPrograms() == 10);
    REQUIRE (deesser.getProgramName (3) == "Bright Mix");
    REQUIRE (multiband.getNumPrograms() == 12);
    REQUIRE (multiband.getProgramName (5) == "Broadcast");
    for (auto* p : std::array<dishsoap::PluginBase*, 2> {{ &deesser, &multiband }})
        for (int program = 0; program < p->getNumPrograms(); ++program)
        {
            p->setCurrentProgram (program);
            for (auto* parameter : p->getParameters()) REQUIRE (std::isfinite (parameter->getValue()));
            if (auto* listen = p->apvts.getParameter ("listen")) REQUIRE (listen->getValue() == 0);
            for (const char* solo : { "so0", "so1", "so2" })
                if (auto* control = p->apvts.getParameter (solo)) REQUIRE (control->getValue() == 0);
        }
}

TEST_CASE ("BitCrush noise rides on the input and stops with it", "[reliability][noise]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto render = [] (float noise, bool withInput, int seconds)
    {
        dishsoap::BitCrushProcessor processor;
        auto& noiseParameter = *processor.getState().getParameter ("noise");
        noiseParameter.setValueNotifyingHost (noiseParameter.convertTo0to1 (noise));
        processor.prepareToPlay (48000.0, 256);
        juce::MidiBuffer midi;
        std::vector<float> out;
        for (int position = 0; position < 48000 * seconds; position += 256)
        {
            juce::AudioBuffer<float> audio (2, 256);
            for (int i = 0; i < 256; ++i)
            {
                const float x = withInput && position + i < 48000
                    ? 0.2f * std::sin ((float) (position + i) * 0.05f) : 0.0f;
                audio.setSample (0, i, x);
                audio.setSample (1, i, x);
            }
            processor.processBlock (audio, midi);
            for (int i = 0; i < 256; ++i)
                out.push_back (audio.getSample (0, i));
        }
        return out;
    };

    // While there is input, Noise is heard (the output differs from Noise 0)...
    const auto noisy = render (0.3f, true, 3), clean = render (0.0f, true, 3);
    double difference = 0.0;
    for (int i = 0; i < 48000; ++i)
        difference += std::abs (noisy[(size_t) i] - clean[(size_t) i]);
    CHECK (difference / 48000.0 > 1.0e-3);

    // ...and a second after the input stops, and with no input at all, silence.
    float tail = 0.0f;
    for (size_t i = 48000 * 2; i < noisy.size(); ++i)
        tail = std::max (tail, std::abs (noisy[i]));
    CHECK (tail < 1.0e-5f);
    float idle = 0.0f;
    for (float v : render (0.3f, false, 1))
        idle = std::max (idle, std::abs (v));
    CHECK (idle < 1.0e-6f);
}

TEST_CASE ("Distortion is silent after a reset and after its input stops", "[reliability][distortion]")
{
    // Bias shifts the curve, so silence came out as a constant offset left to
    // the DC filter: a -26 to -45 dBFS thump after every reset (each render
    // starts with one) and a residual that never settled. Silence in must give
    // silence out on every program.
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DistortionProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        INFO (names.getProgramName (program).toStdString());
        dishsoap::DistortionProcessor distortion;
        distortion.setCurrentProgram (program);
        distortion.prepareToPlay (44100.0, 512);
        juce::MidiBuffer midi;
        int position = 0;
        auto peakOf = [&] (int samples, bool tone)
        {
            float peak = 0.0f;
            for (int done = 0; done < samples; done += 512)
            {
                juce::AudioBuffer<float> audio (2, 512);
                for (int i = 0; i < 512; ++i)
                {
                    const float x = tone ? 0.3f * std::sin ((float) (position + i) * 0.0314f) : 0.0f;
                    audio.setSample (0, i, x);
                    audio.setSample (1, i, x);
                }
                position += 512;
                distortion.processBlock (audio, midi);
                peak = std::max ({ peak, audio.getMagnitude (0, 0, 512), audio.getMagnitude (1, 0, 512) });
            }
            return peak;
        };
        CHECK (peakOf (44100, false) < 1.0e-7f);
        CHECK (peakOf (44100, true) > 0.01f);
        peakOf (2 * 44100, false);
        CHECK (peakOf (44100, false) < 1.0e-7f);
    }
}

TEST_CASE ("Every DrumSynth program plays at the bank's calibrated level", "[reliability][drumsynth][levels]")
{
    // One reference for the bank: a kick, snare and hats pattern played at
    // the same velocity through each program. A program's own `Level` sets
    // its balance; none should sit far above or below the rest.
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DrumSynthProcessor probe;
    std::vector<std::pair<juce::String, float>> peaks;
    for (int program = 0; program < probe.getNumPrograms(); ++program)
    {
        dishsoap::DrumSynthProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (48000.0, 512);
        float peak = 0.0f;
        for (int block = 0; block < 94; ++block)   // about one second
        {
            juce::AudioBuffer<float> audio (2, 512);
            audio.clear();
            juce::MidiBuffer midi;
            if (block == 0)  { midi.addEvent (juce::MidiMessage::noteOn (10, 36, 0.8f), 0);
                               midi.addEvent (juce::MidiMessage::noteOn (10, 42, 0.8f), 0); }
            if (block == 23) { midi.addEvent (juce::MidiMessage::noteOn (10, 38, 0.8f), 0);
                               midi.addEvent (juce::MidiMessage::noteOn (10, 42, 0.8f), 0); }
            if (block == 47)   midi.addEvent (juce::MidiMessage::noteOn (10, 36, 0.8f), 0);
            if (block == 70)   midi.addEvent (juce::MidiMessage::noteOn (10, 38, 0.8f), 0);
            processor.processBlock (audio, midi);
            peak = std::max (peak, audio.getMagnitude (0, 512));
        }
        peaks.emplace_back (processor.getProgramName (program), juce::Decibels::gainToDecibels (peak, -120.0f));
    }
    float loudest = -120.0f, quietest = 0.0f;
    for (const auto& [name, db] : peaks)
    {
        UNSCOPED_INFO (name << ": " << db << " dBFS");
        loudest = std::max (loudest, db);
        quietest = std::min (quietest, db);
    }
    // The bank is calibrated to a -12 dBFS peak reference; programs keep
    // their own balance around it (measured -10.8 to -15.4 dBFS). Eight
    // programs once sat 12.5 dB hot, one above full scale.
    CHECK (loudest < -9.0f);
    CHECK (loudest - quietest < 6.0f);
}

TEST_CASE ("Every factory program sets values its parameters can hold", "[reliability][programs]")
{
    // A program value outside its parameter's range is clamped silently when
    // the program loads: "Velcro Fuzz" asked for Drive 40 of a 36 dB control.
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::array<Factory, 23> effects {{
        [] { return std::make_unique<dishsoap::DistortionProcessor>(); },
        [] { return std::make_unique<dishsoap::CompressorProcessor>(); },
        [] { return std::make_unique<dishsoap::LimiterProcessor>(); },
        [] { return std::make_unique<dishsoap::GateProcessor>(); },
        [] { return std::make_unique<dishsoap::TapeMachineProcessor>(); },
        [] { return std::make_unique<dishsoap::SpectralMeltProcessor>(); },
        [] { return std::make_unique<dishsoap::FlangerProcessor>(); },
        [] { return std::make_unique<dishsoap::RotaryProcessor>(); },
        [] { return std::make_unique<dishsoap::HarmonizerProcessor>(); },
        [] { return std::make_unique<dishsoap::BitCrushProcessor>(); },
        [] { return std::make_unique<dishsoap::ChorusProcessor>(); },
        [] { return std::make_unique<dishsoap::RingModProcessor>(); },
        [] { return std::make_unique<dishsoap::PhaserProcessor>(); },
        [] { return std::make_unique<dishsoap::ImagerProcessor>(); },
        [] { return std::make_unique<dishsoap::DeEsserProcessor>(); },
        [] { return std::make_unique<dishsoap::ReverbProcessor>(); },
        [] { return std::make_unique<dishsoap::MultibandProcessor>(); },
        [] { return std::make_unique<dishsoap::GranulatorProcessor>(); },
        [] { return std::make_unique<dishsoap::RadioProcessor>(); },
        [] { return std::make_unique<dishsoap::VocoderProcessor>(); },
        [] { return std::make_unique<dishsoap::DelayProcessor>(); },
        [] { return std::make_unique<dishsoap::PingPongProcessor>(); },
        [] { return std::make_unique<dishsoap::TapeDelayProcessor>(); },
    }};
    for (const auto& make : effects)
    {
        auto processor = make();
        const auto result = processor->validateFactoryProgramValues();
        INFO (processor->getName().toStdString() << ": " << result.getErrorMessage().toStdString());
        CHECK (result.wasOk());
    }
}

TEST_CASE ("Delay's editor shows every knob at a usable size", "[reliability][editor]")
{
    // The editor once kept a window drawn for four knobs after three more were
    // added; the dials were squeezed to nothing and only their numbers showed.
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DelayProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    juce::Array<juce::Slider*> knobs;
    for (auto* child : editor->getChildren())
        if (auto* slider = dynamic_cast<juce::Slider*> (child))
            knobs.add (slider);
    REQUIRE (knobs.size() == 7);   // time, feedback, tone, mix, taps, tap mix, spread

    for (auto* knob : knobs)
    {
        INFO (knob->getBounds().toString());
        CHECK (knob->isVisible());
        // Room for the dial itself, over the value drawn beneath it.
        CHECK (knob->getWidth() >= dishsoap::DelayEditor::dialSize);
        CHECK (knob->getHeight() - knob->getTextBoxHeight() >= dishsoap::DelayEditor::dialSize);
        CHECK (editor->getLocalBounds().contains (knob->getBounds()));
        for (auto* other : knobs)
            if (other != knob)
                CHECK_FALSE (knob->getBounds().intersects (other->getBounds()));
    }
}

TEST_CASE ("Every effect editor has full-size dials, buttons and drop-downs", "[reliability][editor]")
{
    // A dial is drawn inside its slider with a 4 px margin, so a slider needs
    // pui::knobgrid::dial of room (beside its value read-out) to show the
    // 36 px dial the app's own controls are held to. Several editors used to
    // divide a fixed window among more knobs than it was drawn for.
    juce::ScopedJuceInitialiser_GUI initialise;
    struct Effect { const char* name; Factory make; };
    const Effect effects[] {
        { "BitCrush",    [] { return std::make_unique<dishsoap::BitCrushProcessor>(); } },
        { "Chorus",      [] { return std::make_unique<dishsoap::ChorusProcessor>(); } },
        { "Compressor",  [] { return std::make_unique<dishsoap::CompressorProcessor>(); } },
        { "De-esser",    [] { return std::make_unique<dishsoap::DeEsserProcessor>(); } },
        { "Delay",       [] { return std::make_unique<dishsoap::DelayProcessor>(); } },
        { "Distortion",  [] { return std::make_unique<dishsoap::DistortionProcessor>(); } },
        { "Gate",        [] { return std::make_unique<dishsoap::GateProcessor>(); } },
        { "Imager",      [] { return std::make_unique<dishsoap::ImagerProcessor>(); } },
        { "Limiter",     [] { return std::make_unique<dishsoap::LimiterProcessor>(); } },
        { "Multiband",   [] { return std::make_unique<dishsoap::MultibandProcessor>(); } },
        { "Phaser",      [] { return std::make_unique<dishsoap::PhaserProcessor>(); } },
        { "Ping-Pong",   [] { return std::make_unique<dishsoap::PingPongProcessor>(); } },
        { "Radio",       [] { return std::make_unique<dishsoap::RadioProcessor>(); } },
        { "Reverb",      [] { return std::make_unique<dishsoap::ReverbProcessor>(); } },
        { "Ring Mod",    [] { return std::make_unique<dishsoap::RingModProcessor>(); } },
        { "Tape Delay",  [] { return std::make_unique<dishsoap::TapeDelayProcessor>(); } },
        { "Transient",   [] { return std::make_unique<dishsoap::TransientProcessor>(); } },
        { "Tremolo",     [] { return std::make_unique<dishsoap::TremoloProcessor>(); } },
        { "Vocoder",     [] { return std::make_unique<dishsoap::VocoderProcessor>(); } },
    };

    for (const auto& effect : effects)
    {
        auto processor = effect.make();
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
        REQUIRE (editor != nullptr);

        juce::Array<juce::Slider*> knobs;
        for (auto* child : editor->getChildren())
            if (auto* slider = dynamic_cast<juce::Slider*> (child);
                slider != nullptr && slider->isVisible() && slider->isRotary())
                knobs.add (slider);
        REQUIRE (knobs.size() > 0);

        int smallest = 10000;
        for (auto* knob : knobs)
        {
            const int valueHeight = knob->getTextBoxPosition() == juce::Slider::NoTextBox ? 0 : knob->getTextBoxHeight();
            smallest = juce::jmin (smallest, knob->getWidth(), knob->getHeight() - valueHeight);
            INFO (effect.name << " knob at " << knob->getBounds().toString());
            CHECK (editor->getLocalBounds().contains (knob->getBounds()));
            for (auto* other : knobs)
                if (other != knob)
                    CHECK_FALSE (knob->getBounds().intersects (other->getBounds()));
        }
        INFO (effect.name << ": " << knobs.size() << " knobs in a " << editor->getWidth() << " x "
              << editor->getHeight() << " editor; the smallest has " << smallest << " px for its dial");
        CHECK (smallest >= dishsoap::pui::knobgrid::dial);

        // The buttons and drop-downs beside the knobs are full-size too.
        for (auto* child : editor->getChildren())
        {
            if (! child->isVisible())
                continue;
            if (dynamic_cast<juce::Button*> (child) == nullptr && dynamic_cast<juce::ComboBox*> (child) == nullptr)
                continue;
            INFO (effect.name << " control \"" << child->getTitle() << "\" at " << child->getBounds().toString());
            CHECK (editor->getLocalBounds().contains (child->getBounds()));
            CHECK (juce::jmin (child->getWidth(), child->getHeight()) >= dishsoap::pui::knobgrid::control);
        }
    }
}


namespace
{
    void setParameter (dishsoap::PluginBase& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // Runs a stereo signal through an effect and returns what came out.
    juce::AudioBuffer<float> runStereo (juce::AudioProcessor& processor, const juce::AudioBuffer<float>& input,
                                        double rate = 48000.0, int block = 256)
    {
        processor.setRateAndBufferSizeDetails (rate, block);
        processor.prepareToPlay (rate, block);
        juce::AudioBuffer<float> output (2, input.getNumSamples());
        juce::MidiBuffer midi;
        for (int start = 0; start < input.getNumSamples(); start += block)
        {
            const int count = juce::jmin (block, input.getNumSamples() - start);
            juce::AudioBuffer<float> chunk (2, count);
            for (int channel = 0; channel < 2; ++channel)
                chunk.copyFrom (channel, 0, input, channel, start, count);
            processor.processBlock (chunk, midi);
            for (int channel = 0; channel < 2; ++channel)
                output.copyFrom (channel, start, chunk, channel, 0, count);
        }
        return output;
    }

    float peakIn (const juce::AudioBuffer<float>& buffer, int channel, int from, int to)
    {
        return buffer.getMagnitude (channel, from, to - from);
    }
}

TEST_CASE ("Ping-Pong bounces a centred sound from side to side", "[reliability][pingpong]")
{
    // A click in the middle, as a snare or a vocal is.
    constexpr int rate = 48000, echo = 4800;      // 100 ms
    juce::AudioBuffer<float> input (2, rate);
    input.clear();
    for (int i = 0; i < 48; ++i)
    {
        input.setSample (0, 100 + i, 0.8f);
        input.setSample (1, 100 + i, 0.8f);
    }

    dishsoap::PingPongProcessor processor;
    setParameter (processor, "sync", 0.0f);
    setParameter (processor, "time", 100.0f);
    setParameter (processor, "feedback", 0.6f);
    setParameter (processor, "mix", 1.0f);
    setParameter (processor, "duck", 0.0f);
    setParameter (processor, "tone", 18000.0f);
    setParameter (processor, "cut", 20.0f);
    setParameter (processor, "width", 1.0f);
    const auto wide = runStereo (processor, input);

    // First echo on the left, second on the right, third on the left.
    const auto around = [&] (const juce::AudioBuffer<float>& out, int channel, int which)
    {
        return peakIn (out, channel, 100 + which * echo - 200, 100 + which * echo + 600);
    };
    CHECK (around (wide, 0, 1) > 0.3f);
    CHECK (around (wide, 1, 1) < around (wide, 0, 1) * 0.1f);
    CHECK (around (wide, 1, 2) > 0.15f);
    CHECK (around (wide, 0, 2) < around (wide, 1, 2) * 0.1f);
    CHECK (around (wide, 0, 3) > 0.08f);
    CHECK (around (wide, 1, 3) < around (wide, 0, 3) * 0.1f);

    // Width at zero brings every echo to the middle.
    dishsoap::PingPongProcessor narrow;
    setParameter (narrow, "sync", 0.0f);
    setParameter (narrow, "time", 100.0f);
    setParameter (narrow, "feedback", 0.6f);
    setParameter (narrow, "mix", 1.0f);
    setParameter (narrow, "duck", 0.0f);
    setParameter (narrow, "width", 0.0f);
    const auto mono = runStereo (narrow, input);
    for (int which = 1; which <= 3; ++which)
        CHECK (around (mono, 0, which) == Catch::Approx (around (mono, 1, which)).epsilon (0.02));
}

TEST_CASE ("Chorus Width widens a centred sound at every voice count", "[reliability][chorus]")
{
    // The same tone on both sides. With any width above zero, left and right
    // must come out different, whatever the number of voices.
    constexpr int rate = 48000;
    juce::AudioBuffer<float> input (2, rate);
    for (int i = 0; i < rate; ++i)
    {
        const float x = 0.4f * std::sin ((float) i * 0.0576f);
        input.setSample (0, i, x);
        input.setSample (1, i, x);
    }
    const auto sideLevel = [&] (int voices, float width)
    {
        dishsoap::ChorusProcessor processor;
        setParameter (processor, "voices", (float) voices);
        setParameter (processor, "width", width);
        setParameter (processor, "mix", 1.0f);
        setParameter (processor, "depth", 0.7f);
        setParameter (processor, "rate", 1.2f);
        const auto out = runStereo (processor, input);
        double side = 0.0;
        for (int i = rate / 4; i < rate; ++i)
            side += std::abs (out.getSample (0, i) - out.getSample (1, i));
        return side / (double) (rate - rate / 4);
    };
    for (int voices = 1; voices <= 4; ++voices)
    {
        INFO ("voices " << voices);
        CHECK (sideLevel (voices, 0.0f) < 1.0e-6);
        for (const float width : { 0.5f, 0.667f, 1.0f })
        {
            INFO ("width " << width);
            CHECK (sideLevel (voices, width) > 0.01);
        }
    }
}

TEST_CASE ("Compressor parallel mix, detector, auto-release and modes behave cleanly", "[reliability][compressor]")
{
    constexpr int rate = 48000;
    constexpr int total = 16384;
    juce::AudioBuffer<float> input (2, total);
    for (int i = 0; i < total; ++i)
    {
        const float amp = i < total / 2 ? 0.8f : 0.05f;
        const float x = amp * std::sin (2.0f * juce::MathConstants<float>::pi * 220.0f * (float) i / (float) rate);
        input.setSample (0, i, x);
        input.setSample (1, i, x);
    }

    // Mix = 0% passes phase-locked dry signal delayed by exact lookahead latency.
    dishsoap::CompressorProcessor dryComp;
    setParameter (dryComp, "threshold", -30.0f);
    setParameter (dryComp, "ratio", 10.0f);
    setParameter (dryComp, "attack", 1.0f);
    setParameter (dryComp, "release", 20.0f);
    setParameter (dryComp, "mix", 0.0f);
    const auto dryOut = runStereo (dryComp, input, rate);
    const int lat = dryComp.getLatencySamples();
    REQUIRE (lat > 0);
    float maxDryErr = 0.0f;
    for (int i = lat + 512; i < total; ++i)
        maxDryErr = std::max (maxDryErr, std::abs (dryOut.getSample (0, i) - input.getSample (0, i - lat)));
    CHECK (maxDryErr < 1.0e-5f);

    // Character modes (Clean VCA, Opto, FET, Bus Glue) all stay finite and produce distinct output.
    std::array<float, 4> modeRms {};
    for (int m = 0; m < 4; ++m)
    {
        dishsoap::CompressorProcessor comp;
        setParameter (comp, "threshold", -24.0f);
        setParameter (comp, "ratio", 6.0f);
        setParameter (comp, "attack", 5.0f);
        setParameter (comp, "release", 60.0f);
        setParameter (comp, "mix", 1.0f);
        setParameter (comp, "mode", (float) m);
        const auto out = runStereo (comp, input, rate);
        double sumSq = 0.0;
        for (int i = 2048; i < total / 2; ++i)
        {
            const float v = out.getSample (0, i);
            REQUIRE (std::isfinite (v));
            sumSq += (double) v * v;
        }
        modeRms[(size_t) m] = (float) std::sqrt (sumSq / (double) (total / 2 - 2048));
        CHECK (modeRms[(size_t) m] > 0.01f);
    }
    CHECK (std::abs (modeRms[0] - modeRms[1]) > 0.002f);
    CHECK (std::abs (modeRms[0] - modeRms[2]) > 0.002f);

    // Auto-release holds gain reduction longer after sustained compression than fast manual release.
    auto runReleaseTail = [&] (bool autoRel)
    {
        dishsoap::CompressorProcessor comp;
        setParameter (comp, "threshold", -24.0f);
        setParameter (comp, "ratio", 8.0f);
        setParameter (comp, "attack", 1.0f);
        setParameter (comp, "release", 20.0f);
        setParameter (comp, "auto_rel", autoRel ? 1.0f : 0.0f);
        const auto out = runStereo (comp, input, rate);
        // Measure average amplitude 30 ms after the level drop at total/2.
        const int start = total / 2 + lat + 1440;
        return out.getRMSLevel (0, start, 1024);
    };
    const float manualTail = runReleaseTail (false);
    const float autoTail   = runReleaseTail (true);
    CHECK (autoTail < manualTail * 0.95f);
}

TEST_CASE ("Limiter soft clip, true peak and auto-release work as expected", "[reliability][limiter]")
{
    constexpr int rate = 48000;
    constexpr int total = 8192;

    // Inter-sample-peaking +0.92, +0.92, -0.92, -0.92 pattern (true peak ~ +1.30 > ceiling).
    juce::AudioBuffer<float> isp (2, total);
    for (int i = 0; i < total; ++i)
    {
        const float v = ((i / 2) % 2 == 0) ? 0.92f : -0.92f;
        isp.setSample (0, i, v);
        isp.setSample (1, i, v);
    }

    dishsoap::LimiterProcessor limTp, limSp;
    setParameter (limTp, "ceiling", -0.3f);
    setParameter (limTp, "true_peak", 1.0f);
    setParameter (limSp, "ceiling", -0.3f);
    setParameter (limSp, "true_peak", 0.0f);
    const auto outTp = runStereo (limTp, isp, rate);
    const auto outSp = runStereo (limSp, isp, rate);
    CHECK (limTp.getLatencySamples() == limSp.getLatencySamples());
    CHECK (peakIn (outTp, 0, 2048, total) < peakIn (outSp, 0, 2048, total) - 0.05f);

    // Soft clip pre-shaves transients cleanly and respects ceiling.
    juce::AudioBuffer<float> hot (2, total);
    for (int i = 0; i < total; ++i)
    {
        const float x = 0.85f * std::sin (2.0f * juce::MathConstants<float>::pi * 330.0f * (float) i / (float) rate);
        hot.setSample (0, i, x);
        hot.setSample (1, i, x);
    }
    dishsoap::LimiterProcessor limNoClip, limClip;
    setParameter (limNoClip, "gain", 9.0f);
    setParameter (limNoClip, "ceiling", -1.0f);
    setParameter (limNoClip, "clip", 0.0f);
    setParameter (limClip, "gain", 9.0f);
    setParameter (limClip, "ceiling", -1.0f);
    setParameter (limClip, "clip", 0.8f);
    const auto noClipOut = runStereo (limNoClip, hot, rate);
    const auto clipOut   = runStereo (limClip, hot, rate);
    const float ceilLin = juce::Decibels::decibelsToGain (-1.0f);
    CHECK (peakIn (clipOut, 0, 0, total) <= ceilLin + 1.0e-4f);
    CHECK (limClip.uiGrDb.load() > limNoClip.uiGrDb.load() + 0.5f);
    CHECK (peakIn (noClipOut, 0, 2048, total) <= ceilLin + 1.0e-4f);
}

TEST_CASE ("Imager utility controls invert polarity, swap channels and balance cleanly", "[reliability][imager]")
{
    constexpr int rate = 48000;
    constexpr int total = 8192;

    // 1. Polarity invert L fixes an out-of-phase stereo tone from corr ~ -1 to +1.
    juce::AudioBuffer<float> antiPhase (2, total);
    for (int i = 0; i < total; ++i)
    {
        const float x = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) rate);
        antiPhase.setSample (0, i, x);
        antiPhase.setSample (1, i, -x);
    }
    dishsoap::ImagerProcessor imgInv;
    setParameter (imgInv, "invert_l", 1.0f);
    const auto invOut = runStereo (imgInv, antiPhase, rate);
    CHECK (imgInv.uiCorrValid.load());
    CHECK (imgInv.uiCorr.load() > 0.95f);
    CHECK (peakIn (invOut, 0, 2048, total) > 0.4f);

    // 2. Swap L/R moves a left-only signal onto the right channel.
    juce::AudioBuffer<float> leftOnly (2, total);
    leftOnly.clear();
    for (int i = 0; i < total; ++i)
        leftOnly.setSample (0, i, 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) rate));

    dishsoap::ImagerProcessor imgSwap;
    setParameter (imgSwap, "swap_lr", 1.0f);
    const auto swapOut = runStereo (imgSwap, leftOnly, rate);
    CHECK (peakIn (swapOut, 0, 2048, total) < 1.0e-4f);
    CHECK (peakIn (swapOut, 1, 2048, total) > 0.45f);

    // 3. Stereo balance attenuates opposite channel to 0 at extremes while keeping active channel intact.
    juce::AudioBuffer<float> stereoTone (2, total);
    for (int i = 0; i < total; ++i)
    {
        const float x = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) rate);
        stereoTone.setSample (0, i, x);
        stereoTone.setSample (1, i, x);
    }
    dishsoap::ImagerProcessor imgBal;
    setParameter (imgBal, "balance", -1.0f);
    const auto balLeft = runStereo (imgBal, stereoTone, rate);
    CHECK (peakIn (balLeft, 0, 2048, total) > 0.45f);
    CHECK (peakIn (balLeft, 1, 2048, total) < 1.0e-4f);
}
