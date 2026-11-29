#include <catch2/catch_test_macros.hpp>
#include "instruments/guitar/Guitar.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace
{
    struct TuningFixture { juce::ScopedJuceInitialiser_GUI initialise; };

    void set (dishsoap::GuitarProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    std::vector<float> renderString (double rate, float frequency,
                                    dishsoap::dsp::GuitarExcitation excitation)
    {
        dishsoap::dsp::ModeledGuitarString string;
        string.prepare (rate, 20.0f);
        string.trigger (frequency, excitation);
        std::vector<float> audio ((size_t) (rate * 0.25));
        for (auto& sample : audio) sample = string.render();
        return audio;
    }

    struct PitchEstimate { double cents, confidence, rms; };

    PitchEstimate estimate (const std::vector<float>& signal, double rate,
                            double expected, double startSeconds)
    {
        // Search actual audio, not nominal delay length. Normalize lag correlation for the
        // short decaying envelope and interpolate its peak to avoid integer-lag tuning bias.
        const int low = std::max (2, (int) (rate / expected * 0.85));
        const int high = (int) (rate / expected * 1.15);
        std::vector<double> scores ((size_t) high + 2u);
        const int start = (int) (rate * startSeconds), end = start + (int) (rate * 0.08);
        double energy = 0.0;
        for (int i = start; i < end; ++i)
            energy += (double) signal[(size_t) i] * signal[(size_t) i];
        int best = low;
        for (int lag = low; lag <= high; ++lag)
        {
            double dot = 0.0, aa = 0.0, bb = 0.0;
            for (int i = start; i < end; ++i)
            {
                const double a = signal[(size_t) i], b = signal[(size_t) (i + lag)];
                dot += a * b; aa += a * a; bb += b * b;
            }
            scores[(size_t) lag] = dot / std::sqrt (std::max (1.0e-30, aa * bb));
            if (scores[(size_t) lag] > scores[(size_t) best]) best = lag;
        }
        if (best == low || best == high)
            return { std::numeric_limits<double>::infinity(), 0.0, 0.0 };
        const double a = scores[(size_t) (best - 1)], b = scores[(size_t) best];
        const double c = scores[(size_t) (best + 1)];
        const double offset = 0.5 * (a - c) / (a - 2.0 * b + c);
        return { 1200.0 * std::log2 (rate / ((double) best + offset) / expected), b,
                 std::sqrt (energy / (double) (end - start)) };
    }

    juce::ComboBox* tuningMenu (juce::Component& component)
    {
        if (component.getComponentID() == "guitar-tuning")
            return dynamic_cast<juce::ComboBox*> (&component);
        for (auto* child : component.getChildren())
            if (auto* result = tuningMenu (*child)) return result;
        return nullptr;
    }
}

TEST_CASE ("Guitar calibrated clean and palm-muted pitch spans low A through the upper fretboard", "[guitar-tuning]")
{
    using namespace dishsoap::dsp;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int note : { 33, 35, 36, 40, 52, 64, 76, 88 })
            for (float pressure : { -1.0f, 0.22f, 0.82f, 0.95f })
                for (float position : { 0.05f, 0.20f })
                {
                    INFO ("rate=" << rate << " note=" << note << " palm=" << pressure << " pos=" << position);
                    GuitarExcitation excitation;
                    excitation.stiffness = 0.16f;
                    excitation.seed = 0x50414c4du;
                    excitation.palmPosition = position;
                    if (pressure >= 0.0f)
                    {
                        excitation.articulation = GuitarArticulation::palmMute;
                        excitation.palmPressure = pressure;
                    }
                    const auto frequency = guitarMidiFrequency (note);
                    const auto audio = renderString (rate, frequency, excitation);
                    for (double start : { 0.03, 0.08 })
                    {
                        const auto pitch = estimate (audio, rate, frequency, start);
                        INFO ("start=" << start << " cents=" << pitch.cents);
                        CHECK (std::isfinite (pitch.cents));
                        CHECK (pitch.confidence > 0.85);
                        CHECK (pitch.rms > 5.0e-6);
                        const double tolerance = pressure < 0.0f ? 2.0 : (start < 0.05 ? 15.0 : 8.0);
                        CHECK (std::abs (pitch.cents) < tolerance);
                    }
                }
}

TEST_CASE ("Guitar tuning compensation remains bounded at extreme model settings", "[guitar-tuning]")
{
    using namespace dishsoap::dsp;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (float frequency : { 20.0f, 55.0f, 659.25f, 5274.04f, 16000.0f })
            for (float brightness : { 0.0f, 1.0f })
                for (float stiffness : { 0.0f, 1.0f })
                {
                    GuitarExcitation excitation;
                    excitation.articulation = GuitarArticulation::palmMute;
                    excitation.brightness = brightness;
                    excitation.stiffness = stiffness;
                    excitation.palmPressure = 1.0f;
                    excitation.palmPosition = 0.24f;
                    const auto audio = renderString (rate, frequency, excitation);
                    CHECK (std::all_of (audio.begin(), audio.end(), [] (float value)
                    {
                        return std::isfinite (value) && std::abs (value) <= 1.5f;
                    }));
                }
}

TEST_CASE ("Guitar baritone bank has room for the full downward bend range", "[guitar-tuning]")
{
    using namespace dishsoap::dsp;
    for (float target : { 27.5f, 13.75f })
    {
        ModeledGuitarBank bank;
        bank.setOpenTuning (guitarTunings[7]); // Safe even before preparation.
        bank.prepare (48000.0);
        GuitarExcitation excitation;
        excitation.seed = 77u;
        bank.trigger (0, 33, excitation);
        bank.string (0).setTargetFrequency (target);
        std::vector<float> audio (12000);
        for (auto& sample : audio) sample = bank.render()[0];
        const auto pitch = estimate (audio, 48000.0, target, 0.08);
        CHECK (pitch.confidence > 0.9);
        CHECK (std::abs (pitch.cents) < 2.0);
    }
}

TEST_CASE ("Guitar palm pitch recalibrates after brightness pressure and slide changes", "[guitar-tuning]")
{
    using namespace dishsoap::dsp;
    ModeledGuitarString string;
    string.prepare (48000.0);
    GuitarExcitation excitation;
    excitation.articulation = GuitarArticulation::palmMute;
    excitation.palmPressure = 0.3f;
    excitation.stiffness = 0.3f;
    string.trigger (164.8138f, excitation);
    for (int i = 0; i < 256; ++i) static_cast<void> (string.render());
    string.setBrightness (0.90f);
    string.setPalmContact (0.65f, 0.18f);
    string.setTargetFrequency (174.6141f, 7.0f);
    std::vector<float> audio (12000);
    for (auto& sample : audio) sample = string.render();
    const auto pitch = estimate (audio, 48000.0, 174.6141, 0.08);
    CHECK (pitch.confidence > 0.9);
    CHECK (std::abs (pitch.cents) < 8.0);
}

TEST_CASE_METHOD (TuningFixture, "Guitar adds low tunings without remapping original automation", "[guitar-tuning]")
{
    dishsoap::GuitarProcessor processor;
    auto* original = processor.apvts.getParameter ("tuning");
    REQUIRE (original != nullptr);
    CHECK (original->getNumSteps() == 4);
    for (int i = 0; i < 4; ++i)
    {
        CHECK (std::abs (original->convertTo0to1 ((float) i) - (float) i / 3.0f) < 1.0e-7f);
        CHECK ((int) original->convertFrom0to1 ((float) i / 3.0f) == i);
    }
    CHECK (processor.apvts.getParameter ("lowtuning")->getParameterIndex() == 26);
    for (int low = 1; low <= 4; ++low)
    {
        INFO (low);
        set (processor, "lowtuning", (float) low);
        processor.prepareToPlay (48000.0, 128);
        juce::AudioBuffer<float> block (2, 128);
        juce::MidiBuffer midi;
        for (const auto note : dishsoap::dsp::guitarTunings[(size_t) low + 3u])
            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
        processor.processBlock (block, midi);
        CHECK (processor.uiVoicedNoteCount.load() == 6);
        for (const auto& fret : processor.uiFret) CHECK (fret.load() == 0);
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        processor.setCurrentProgram (0);
        CHECK (processor.apvts.getRawParameterValue ("lowtuning")->load() <= 0.0f);
        processor.setStateInformation (state.getData(), (int) state.getSize());
        CHECK ((int) processor.apvts.getRawParameterValue ("lowtuning")->load() == low);
    }
}

TEST_CASE_METHOD (TuningFixture, "Guitar old states clear the new low-tuning override", "[guitar-tuning]")
{
    dishsoap::GuitarProcessor processor;
    set (processor, "tuning", 1.0f);
    auto legacy = processor.apvts.copyState().createXml();
    for (auto* child : legacy->getChildIterator())
        if (child->getStringAttribute ("id") == "lowtuning")
        {
            legacy->removeChildElement (child, true);
            break;
        }
    juce::MemoryBlock data;
    juce::AudioProcessor::copyXmlToBinary (*legacy, data);
    set (processor, "lowtuning", 4.0f);
    processor.setStateInformation (data.getData(), (int) data.getSize());
    CHECK ((int) processor.apvts.getRawParameterValue ("tuning")->load() == 1);
    CHECK (processor.apvts.getRawParameterValue ("lowtuning")->load() <= 0.0f);
}

TEST_CASE_METHOD (TuningFixture, "Guitar tuning changes do not retune a sounding MIDI note", "[guitar-tuning]")
{
    dishsoap::GuitarProcessor reference, changed;
    for (auto* processor : { &reference, &changed })
    {
        set (*processor, "body", 0.0f);
        set (*processor, "coupling", 0.0f);
        processor->prepareToPlay (48000.0, 128);
    }
    float maximumDifference = 0.0f;
    for (int block = 0; block < 30; ++block)
    {
        if (block == 5) set (changed, "lowtuning", 4.0f);
        juce::AudioBuffer<float> a (2, 128), b (2, 128);
        juce::MidiBuffer midiA, midiB;
        if (block == 0)
        {
            const auto message = juce::MidiMessage::noteOn (1, 52, (juce::uint8) 100);
            midiA.addEvent (message, 0); midiB.addEvent (message, 0);
        }
        reference.processBlock (a, midiA);
        changed.processBlock (b, midiB);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i)
                maximumDifference = std::max (maximumDifference,
                    std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
    }
    CHECK (maximumDifference < 1.0e-7f);
}

TEST_CASE_METHOD (TuningFixture, "Guitar tuning menu combines compatible parameters and follows host changes", "[guitar-tuning]")
{
    dishsoap::GuitarProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* menu = tuningMenu (*editor);
    REQUIRE (menu != nullptr);
    CHECK (menu->getNumItems() == 8);
    for (int index : { 4, 5, 6, 7, 3, 1, 0 })
    {
        menu->setSelectedItemIndex (index, juce::sendNotificationSync);
        const int low = (int) processor.apvts.getRawParameterValue ("lowtuning")->load();
        CHECK (low == (index < 4 ? 0 : index - 3));
        CHECK (menu->getSelectedItemIndex() == index);
        if (index < 4)
            CHECK ((int) processor.apvts.getRawParameterValue ("tuning")->load() == index);
    }
    set (processor, "lowtuning", 2.0f);
    CHECK (menu->getSelectedItemIndex() == 5);
    set (processor, "tuning", 2.0f);
    CHECK (menu->getSelectedItemIndex() == 5); // Low override remains explicit until cleared.
    set (processor, "lowtuning", 0.0f);
    CHECK (menu->getSelectedItemIndex() == 2);
}

TEST_CASE_METHOD (TuningFixture, "Guitar low-tuning editor snapshot", "[.guitar-tuning-preview]")
{
    dishsoap::GuitarProcessor processor;
    set (processor, "lowtuning", 4.0f);
    set (processor, "mode", 2.0f);
    processor.prepareToPlay (48000.0, 128);
    juce::AudioBuffer<float> block (2, 128);
    juce::MidiBuffer midi;
    for (int note : { 33, 40, 45 })
        midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
    processor.processBlock (block, midi);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    const auto directory = juce::File::getCurrentWorkingDirectory().getChildFile ("build/guitar-review");
    REQUIRE (directory.createDirectory().wasOk());
    auto output = directory.getChildFile ("low-tuning-editor.png").createOutputStream();
    REQUIRE (output != nullptr);
    output->setPosition (0);
    output->truncate();
    juce::PNGImageFormat png;
    CHECK (png.writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), *output));
}
