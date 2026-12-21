#include <catch2/catch_test_macros.hpp>
#include "instruments/guitar/Guitar.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    using namespace dishsoap;
    struct CharacterFixture { juce::ScopedJuceInitialiser_GUI initialise; };

    // Exact comparisons are intentional for bypass and repeatability, not approximate DSP values.
    bool same (float a, float b) { return std::abs (a - b) <= 0.0f; }

    void set (GuitarProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    double response (int profile, double rate, double frequency)
    {
        dsp::GuitarPickupColour colour;
        colour.prepare (rate, profile);
        double inputEnergy = 0, outputEnergy = 0;
        for (int i = 0; i < (int) rate / 5; ++i)
        {
            const float input = (float) std::sin (6.283185307179586 * frequency * i / rate);
            const float output = colour.process (input);
            if (i > (int) rate / 10)
            {
                inputEnergy += input * input;
                outputEnergy += output * output;
            }
        }
        return std::sqrt (outputEnergy / inputEnergy);
    }

    std::vector<float> performance (int blockSize, int profile, float feel,
                                    bool doubled = true, bool automate = false, bool panic = false)
    {
        GuitarProcessor processor;
        processor.setCurrentProgram (21);
        set (processor, "pickupvoice", (float) profile);
        set (processor, "doublefeel", feel);
        set (processor, "double", doubled ? 0.8f : 0.0f);
        processor.prepareToPlay (48000.0, blockSize);
        constexpr int total = 24000;
        juce::MidiBuffer timeline;
        for (int start : { 0, 3600, 7200, 10800, 14400, 18000 })
            for (int note : { 36, 43, 48 })
            {
                timeline.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), start);
                timeline.addEvent (juce::MidiMessage::noteOff (1, note), start + 2100);
            }
        if (panic) timeline.addEvent (juce::MidiMessage::allSoundOff (1), 19000);
        std::vector<float> output ((size_t) total * 2u);
        for (int position = 0; position < total;)
        {
            // Change while the first chord's double is still queued, not just between picks.
            if (automate && position == 150)
            {
                set (processor, "pickupvoice", 2.0f);
                set (processor, "pickup", 0.38f);
                set (processor, "pickupamt", 0.30f);
            }
            int count = std::min (blockSize, total - position);
            if (automate && position < 150) count = std::min (count, 150 - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            midi.addEvents (timeline, position, count, -position);
            processor.processBlock (block, midi);
            for (int i = 0; i < count; ++i)
                for (int channel = 0; channel < 2; ++channel)
                    output[(size_t) (position + i) * 2u + (size_t) channel] = block.getSample (channel, i);
            position += count;
        }
        return output;
    }

    double maximumDifference (const std::vector<float>& a, const std::vector<float>& b)
    {
        REQUIRE (a.size() == b.size());
        double difference = 0;
        for (size_t i = 0; i < a.size(); ++i)
            difference = std::max (difference, std::abs ((double) a[i] - b[i]));
        return difference;
    }

    juce::Component* find (juce::Component& parent, const juce::String& id)
    {
        if (parent.getComponentID() == id) return &parent;
        for (auto* child : parent.getChildren())
            if (auto* found = find (*child, id)) return found;
        return nullptr;
    }
}

TEST_CASE ("Guitar pickup colours have linear rate-consistent response and exact Classic bypass", "[guitar-character]")
{
    for (double rate : { 8000.0, 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        dishsoap::dsp::GuitarPickupColour bypass;
        bypass.prepare (rate);
        bool exact = true;
        for (int i = 0; i < 4096; ++i)
        {
            const float input = (float) std::sin (i * 0.13) * 0.8f;
            exact &= same (bypass.process (input), input);
        }
        CHECK (exact);
        for (int profile : { 1, 2 })
        {
            INFO (rate << " Hz, pickup " << profile);
            CHECK (std::abs (response (profile, rate, 100.0) - 1.0) < 0.01);
            if (rate > 8000.0)
            {
                CHECK (response (profile, rate, 10000.0) < 0.25);
                const double reference = response (profile, 48000.0, 2000.0);
                CHECK (std::abs (response (profile, rate, 2000.0) - reference) < 0.025);
            }
            dishsoap::dsp::GuitarPickupColour full, half;
            full.prepare (rate, profile); half.prepare (rate, profile);
            bool finite = true;
            float peak = 0, error = 0;
            for (int i = 0; i < 8192; ++i)
            {
                const float input = (float) std::sin (i * 0.43);
                if (i == 2100) { full.setProfile (3 - profile); half.setProfile (3 - profile); }
                const float a = full.process (input), b = half.process (input * 0.5f);
                finite &= std::isfinite (a) && std::isfinite (b);
                peak = std::max (peak, std::abs (a));
                error = std::max (error, std::abs (a * 0.5f - b));
            }
            CHECK (finite); CHECK (peak < 1.6f); CHECK (error < 1.0e-6f);
            full.reset();
            CHECK (std::abs (full.process (0.0f)) <= 0.0f);
        }
    }
    CHECK (response (2, 48000.0, 5000.0) > response (1, 48000.0, 5000.0) * 1.8);
}

TEST_CASE ("Guitar pickup selection crossfades and returns to exact bypass", "[guitar-character]")
{
    dishsoap::dsp::GuitarPickupColour smooth, immediate;
    smooth.prepare (48000.0); immediate.prepare (48000.0, 1);
    float change = 0, hardChange = 0;
    for (int i = 0; i < 5000; ++i)
    {
        const float input = (float) std::sin (i * 1.17);
        if (i == 1024) smooth.setProfile (1);
        const float filtered = immediate.process (input), output = smooth.process (input);
        if (i == 1024) { change = std::abs (output - input); hardChange = std::abs (filtered - input); }
    }
    CHECK (hardChange > 0.1f);
    CHECK (change < hardChange * 0.01f);
    smooth.setProfile (0);
    for (int i = 0; i < 6000; ++i) smooth.process (0.0f);
    CHECK (same (smooth.process (0.25f), 0.25f));
}

TEST_CASE ("Guitar double variations are bounded independent and deterministic", "[guitar-character]")
{
    using dishsoap::dsp::guitarDoubleVariation;
    bool bounded = true, repeatable = true;
    float minimum = 10, maximum = -10;
    double energy = 0;
    for (std::uint32_t seed = 0; seed < 512; ++seed)
    {
        const auto a = guitarDoubleVariation (seed, 1), b = guitarDoubleVariation (seed, 1);
        const auto off = guitarDoubleVariation (seed, 0);
        bounded &= std::abs (a.milliseconds) <= 4 && std::abs (a.velocity) <= 0.045f
            && std::abs (a.pickPosition) <= 0.015f && std::abs (a.hardness) <= 0.08f;
        repeatable &= same (a.milliseconds, b.milliseconds) && same (a.velocity, b.velocity)
            && same (a.pickPosition, b.pickPosition) && same (a.hardness, b.hardness)
            && same (off.milliseconds, 0) && same (off.velocity, 0)
            && same (off.pickPosition, 0) && same (off.hardness, 0);
        minimum = std::min (minimum, a.milliseconds); maximum = std::max (maximum, a.milliseconds);
        energy += a.velocity * a.velocity + a.pickPosition * a.pickPosition + a.hardness * a.hardness;
    }
    CHECK (bounded); CHECK (repeatable); CHECK (minimum < -3.8f); CHECK (maximum > 3.8f);
    CHECK (energy > 0.5);
}

TEST_CASE_METHOD (CharacterFixture, "Guitar character controls preserve callback timing panic and single takes", "[guitar-character]")
{
    for (int profile : { 0, 1, 2 })
    {
        const auto small = performance (64, profile, 0.85f, true, true, true);
        CHECK (maximumDifference (small, performance (511, profile, 0.85f, true, true, true)) < 1.0e-6);
        CHECK (maximumDifference (small, performance (64, profile, 0.85f, true, true, true)) <= 0.0);
        float afterPanic = 0;
        for (size_t i = 19000u * 2u; i < small.size(); ++i) afterPanic = std::max (afterPanic, std::abs (small[i]));
        CHECK (afterPanic <= 0.0f);
    }
    CHECK (maximumDifference (performance (128, 1, 0), performance (128, 1, 1)) > 0.001);
    CHECK (maximumDifference (performance (128, 1, 0, false), performance (128, 1, 1, false)) <= 0.0);
}

TEST_CASE_METHOD (CharacterFixture, "Guitar live pickup position changes an already ringing string", "[guitar-character]")
{
    dishsoap::dsp::ModeledGuitarString reference, changed;
    reference.prepare (48000); changed.prepare (48000);
    dishsoap::dsp::GuitarExcitation excitation;
    excitation.pickupAmount = 0.8f;
    reference.trigger (220, excitation); changed.trigger (220, excitation);
    float firstDifference = 0, laterDifference = 0;
    for (int i = 0; i < 12000; ++i)
    {
        if (i == 2400) changed.setPickup (0.38f, 1.0f);
        const float delta = std::abs (reference.render() - changed.render());
        if (i == 2400) firstDifference = delta;
        if (i > 3000) laterDifference = std::max (laterDifference, delta);
    }
    CHECK (laterDifference > 0.01f);
    CHECK (firstDifference < laterDifference * 0.10f);
}

TEST_CASE_METHOD (CharacterFixture, "Guitar appended character controls preserve original programs and old states", "[guitar-character]")
{
    GuitarProcessor processor;
    CHECK (processor.getNumPrograms() == 44);
    CHECK (processor.apvts.getParameter ("pickupvoice")->getParameterIndex() == 27);
    CHECK (processor.apvts.getParameter ("doublefeel")->getParameterIndex() == 28);
    CHECK (processor.apvts.getParameter ("bloom")->getParameterIndex() == 30);
    CHECK (processor.apvts.getParameter ("fretnoise")->getParameterIndex() == 31);
    CHECK (processor.apvts.getParameter ("shimmer")->getParameterIndex() == 32);
    CHECK (processor.apvts.getParameter ("vibrato")->getParameterIndex() == 33);
    for (int program = 0; program < 20; ++program)
    {
        processor.setCurrentProgram (program);
        CHECK (processor.apvts.getRawParameterValue ("pickupvoice")->load() <= 0.0f);
        CHECK (processor.apvts.getRawParameterValue ("doublefeel")->load() <= 0.0f);
        CHECK (processor.apvts.getRawParameterValue ("bloom")->load() <= 0.0f);
        CHECK (processor.apvts.getRawParameterValue ("fretnoise")->load() <= 0.0f);
        CHECK (processor.apvts.getRawParameterValue ("shimmer")->load() <= 0.0f);
        CHECK (processor.apvts.getRawParameterValue ("vibrato")->load() <= 0.0f);
    }
    processor.setCurrentProgram (0);
    auto legacy = processor.apvts.copyState().createXml();
    for (const char* id : { "pickupvoice", "doublefeel", "bloom", "fretnoise", "shimmer", "vibrato" })
        for (auto* child : legacy->getChildIterator())
            if (child->getStringAttribute ("id") == id) { legacy->removeChildElement (child, true); break; }
    processor.setCurrentProgram (21);
    juce::MemoryBlock newState, oldState;
    processor.getStateInformation (newState);
    juce::AudioProcessor::copyXmlToBinary (*legacy, oldState);
    processor.setStateInformation (oldState.getData(), (int) oldState.getSize());
    CHECK (processor.apvts.getRawParameterValue ("pickupvoice")->load() <= 0.0f);
    CHECK (processor.apvts.getRawParameterValue ("doublefeel")->load() <= 0.0f);
    CHECK (processor.apvts.getRawParameterValue ("bloom")->load() <= 0.0f);
    CHECK (processor.apvts.getRawParameterValue ("fretnoise")->load() <= 0.0f);
    CHECK (processor.apvts.getRawParameterValue ("shimmer")->load() <= 0.0f);
    CHECK (processor.apvts.getRawParameterValue ("vibrato")->load() <= 0.0f);
    processor.setStateInformation (newState.getData(), (int) newState.getSize());
    CHECK ((int) processor.apvts.getRawParameterValue ("pickupvoice")->load() == 1);
    CHECK (std::abs (processor.apvts.getRawParameterValue ("doublefeel")->load() - 0.32f) < 0.0001f);
}

TEST_CASE_METHOD (CharacterFixture, "Guitar new presets have headroom and mono energy on their own tuning", "[guitar-character]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int program = 20; program < 44; ++program)
        {
            GuitarProcessor processor;
            processor.setCurrentProgram (program);
            INFO (processor.getProgramName (program) << ", " << rate);
            processor.prepareToPlay (rate, 257);
            const auto tuning = dsp::guitarTuningIndex (
                (int) processor.apvts.getRawParameterValue ("tuning")->load(),
                (int) processor.apvts.getRawParameterValue ("lowtuning")->load());
            juce::MidiBuffer timeline;
            for (int hit = 0; hit < 4; ++hit)
                for (int note : dsp::guitarTunings[(size_t) tuning])
                {
                    timeline.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 120),
                                       (int) (rate * 0.18 * hit));
                    timeline.addEvent (juce::MidiMessage::noteOff (1, note),
                                       (int) (rate * (0.18 * hit + 0.12)));
                }
            float peak = 0; double stereo = 0, mono = 0, dc = 0; bool finite = true;
            const int total = (int) rate;
            for (int position = 0; position < total; position += 257)
            {
                const int count = std::min (257, total - position);
                juce::AudioBuffer<float> block (2, count); juce::MidiBuffer midi;
                midi.addEvents (timeline, position, count, -position);
                processor.processBlock (block, midi);
                for (int i = 0; i < count; ++i)
                {
                    const double l = block.getSample (0, i), r = block.getSample (1, i);
                    finite &= std::isfinite (l) && std::isfinite (r);
                    peak = std::max (peak, (float) std::max (std::abs (l), std::abs (r)));
                    stereo += (l*l + r*r) * 0.5; mono += (l+r)*(l+r)*0.25; dc += (l+r)*0.5;
                }
            }
            INFO ("peak " << peak << ", mono/stereo " << mono / stereo);
            CHECK (finite); CHECK (peak > 0.001f); CHECK (peak < 1.0f);
            CHECK (mono > stereo * 0.70); CHECK (std::abs (dc / total) < 0.003);
        }
}

TEST_CASE_METHOD (CharacterFixture, "Guitar pickup and double-feel editor controls are attached", "[guitar-character]")
{
    GuitarProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* menu = dynamic_cast<juce::ComboBox*> (find (*editor, "guitar-pickupvoice"));
    auto* feel = dynamic_cast<juce::Slider*> (find (*editor, "guitar-doublefeel"));
    auto* advanced = dynamic_cast<juce::TextButton*> (find (*editor, "guitar-advanced"));
    REQUIRE (menu != nullptr); REQUIRE (feel != nullptr); REQUIRE (advanced != nullptr);
    CHECK (menu->getNumItems() == 3); CHECK (! feel->isShowing());
    menu->setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK ((int) processor.apvts.getRawParameterValue ("pickupvoice")->load() == 2);
    set (processor, "pickupvoice", 1);
    CHECK (menu->getSelectedItemIndex() == 1);
    advanced->setToggleState (true, juce::dontSendNotification); advanced->onClick();
    CHECK (feel->getParentComponent()->isVisible());
    feel->setValue (0.73, juce::sendNotificationSync);
    CHECK (std::abs (processor.apvts.getRawParameterValue ("doublefeel")->load() - 0.73f) < 0.0001f);
    processor.setCurrentProgram (21);
    CHECK (std::abs (feel->getValue() - 0.32) < 0.0001);
}

TEST_CASE_METHOD (CharacterFixture, "Guitar character editor snapshots", "[.guitar-character-preview]")
{
    GuitarProcessor processor;
    processor.setCurrentProgram (26);
    processor.prepareToPlay (48000, 128);
    juce::AudioBuffer<float> block (2, 128); juce::MidiBuffer midi;
    for (int note : { 33, 40, 45 }) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
    processor.processBlock (block, midi);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    const auto directory = juce::File::getCurrentWorkingDirectory().getChildFile ("build/guitar-review");
    REQUIRE (directory.createDirectory().wasOk());
    for (bool expanded : { false, true })
    {
        if (expanded)
        {
            auto* advanced = dynamic_cast<juce::TextButton*> (find (*editor, "guitar-advanced"));
            REQUIRE (advanced != nullptr);
            advanced->setToggleState (true, juce::dontSendNotification); advanced->onClick();
            set (processor, "pickupvoice", 2);
        }
        auto output = directory.getChildFile (expanded ? "character-expanded.png" : "character-compact.png").createOutputStream();
        REQUIRE (output != nullptr); output->setPosition (0); output->truncate();
        juce::PNGImageFormat png;
        CHECK (png.writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), *output));
    }
}

TEST_CASE_METHOD (CharacterFixture, "Guitar pluck bloom, fret noise, shimmer, and vibrato are musical and callback-invariant", "[guitar-character]")
{
    constexpr double rate = 48000.0;

    // 1. Pluck bloom: sharpens initial ~20 ms attack pitch, then settles to target pitch by ~80 ms.
    auto estimateCents = [rate] (const std::vector<float>& sig, double expected, double startSec, double winSec)
    {
        const int low = std::max (2, (int) (rate / expected * 0.85));
        const int high = (int) (rate / expected * 1.15);
        const int start = (int) (rate * startSec);
        const int end = start + (int) (rate * winSec);
        std::vector<double> scores ((size_t) high + 2u);
        int best = low;
        for (int lag = low; lag <= high; ++lag)
        {
            double dot = 0.0, aa = 0.0, bb = 0.0;
            for (int i = start; i < end; ++i)
            {
                const double a = sig[(size_t) i], b = sig[(size_t) (i + lag)];
                dot += a * b; aa += a * a; bb += b * b;
            }
            scores[(size_t) lag] = dot / std::sqrt (std::max (1.0e-30, aa * bb));
            if (scores[(size_t) lag] > scores[(size_t) best]) best = lag;
        }
        const double a = scores[(size_t) (best - 1)], b = scores[(size_t) best], c = scores[(size_t) (best + 1)];
        const double offset = 0.5 * (a - c) / (a - 2.0 * b + c);
        return 1200.0 * std::log2 (rate / ((double) best + offset) / expected);
    };
    {
        dsp::ModeledGuitarString flat, bloom;
        flat.prepare (rate, 20.0f); bloom.prepare (rate, 20.0f);
        dsp::GuitarExcitation ex;
        ex.velocity = 1.0f; ex.stringGauge = 0.9f; ex.seed = 42u;
        flat.trigger (110.0f, ex);
        ex.pluckBloom = 0.8f;
        bloom.trigger (110.0f, ex);
        std::vector<float> flatAudio (9600), bloomAudio (9600);
        for (size_t i = 0; i < flatAudio.size(); ++i)
        {
            flatAudio[i] = flat.render();
            bloomAudio[i] = bloom.render();
        }
        const double flatAttack = estimateCents (flatAudio, 110.0, 0.005, 0.025);
        const double bloomAttack = estimateCents (bloomAudio, 110.0, 0.005, 0.025);
        const double bloomSettled = estimateCents (bloomAudio, 110.0, 0.095, 0.060);
        INFO ("flatAttack=" << flatAttack << " bloomAttack=" << bloomAttack << " bloomSettled=" << bloomSettled);
        CHECK (bloomAttack > flatAttack + 4.0);
        CHECK (std::abs (bloomSettled) < 3.5);
    }

    // 2. Fret & Slide noise: adds bounded finite grit on hard low hits and legato slides with low DC.
    {
        dsp::ModeledGuitarString clean, gritty;
        clean.prepare (rate, 20.0f); gritty.prepare (rate, 20.0f);
        dsp::GuitarExcitation ex;
        ex.velocity = 1.0f; ex.stringGauge = 0.95f; ex.seed = 99u;
        clean.trigger (82.41f, ex);
        ex.fretNoise = 0.8f;
        gritty.trigger (82.41f, ex);
        double diff = 0.0, dc = 0.0; float peak = 0.0f; bool finite = true;
        for (int i = 0; i < 16000; ++i)
        {
            if (i == 4000)
            {
                clean.articulateLegato (110.0f, dsp::GuitarLegatoGesture::slide, 0.9f, 60.0f);
                gritty.articulateLegato (110.0f, dsp::GuitarLegatoGesture::slide, 0.9f, 60.0f);
            }
            const float a = clean.render(), b = gritty.render();
            finite &= std::isfinite (b);
            peak = std::max (peak, std::abs (b));
            dc += b;
            diff = std::max (diff, std::abs ((double) (b - a)));
        }
        CHECK (finite);
        CHECK (peak < 1.5f);
        CHECK (std::abs (dc / 16000.0) < 0.003);
        CHECK (diff > 0.003);
    }

    // 3. String shimmer: modulates held notes while shimmer=0 stays untouched.
    {
        dsp::ModeledGuitarString plain, shim;
        plain.prepare (rate, 20.0f); shim.prepare (rate, 20.0f);
        dsp::GuitarExcitation ex;
        ex.velocity = 0.85f; ex.seed = 123u;
        plain.trigger (196.0f, ex);
        ex.shimmer = 0.8f;
        shim.trigger (196.0f, ex);
        double diff = 0.0;
        for (int i = 0; i < 12000; ++i)
            diff = std::max (diff, std::abs ((double) (shim.render() - plain.render())));
        CHECK (diff > 0.01);
    }

    // 4. Vibrato (knob and CC1 Mod Wheel) modulates pitch smoothly and stays callback-size invariant.
    auto renderVib = [rate] (int blockSize, float knob, int cc1)
    {
        GuitarProcessor p;
        set (p, "vibrato", knob);
        set (p, "body", 0.0f);
        set (p, "coupling", 0.0f);
        p.prepareToPlay (rate, blockSize);
        std::vector<float> out (16000);
        for (int pos = 0; pos < 16000; pos += blockSize)
        {
            const int count = std::min (blockSize, 16000 - pos);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            if (pos == 0)
            {
                if (cc1 > 0) midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, cc1), 0);
                midi.addEvent (juce::MidiMessage::noteOn (1, 52, (juce::uint8) 104), 0);
            }
            p.processBlock (block, midi);
            for (int i = 0; i < count; ++i)
                out[(size_t) (pos + i)] = block.getSample (0, i);
        }
        return out;
    };
    const auto dry = renderVib (128, 0.0f, 0);
    const auto knobSmall = renderVib (64, 0.7f, 0);
    const auto knobLarge = renderVib (511, 0.7f, 0);
    const auto wheelVib = renderVib (128, 0.0f, 110);
    double knobDiff = 0.0, blockDiff = 0.0, wheelDiff = 0.0;
    for (size_t i = 0; i < dry.size(); ++i)
    {
        knobDiff = std::max (knobDiff, std::abs ((double) (knobSmall[i] - dry[i])));
        blockDiff = std::max (blockDiff, std::abs ((double) (knobSmall[i] - knobLarge[i])));
        wheelDiff = std::max (wheelDiff, std::abs ((double) (wheelVib[i] - dry[i])));
    }
    CHECK (knobDiff > 0.01);
    CHECK (wheelDiff > 0.01);
    CHECK (blockDiff < 1.0e-6);
}
