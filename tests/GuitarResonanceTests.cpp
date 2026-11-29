#include <catch2/catch_test_macros.hpp>
#include "instruments/guitar/Guitar.h"
#include "dsp/GuitarTunings.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
    using namespace dishsoap;
    struct ResonanceFixture { juce::ScopedJuceInitialiser_GUI initialise; };
    void set (GuitarProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // Frozen immediate-update body response from the preceding checkpoint. It pins static tone
    // and quantifies the old first-sample change without asserting a new subjective tonal target.
    struct ImmediateBody
    {
        struct Mode
        {
            float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            void set (double rate, float frequency, float q)
            {
                const float omega = 6.28318530718f * frequency / (float) rate;
                const float alpha = std::sin (omega) / (2 * q), a0 = 1 + alpha;
                b0 = alpha / a0; b2 = -alpha / a0;
                a1 = -2 * std::cos (omega) / a0; a2 = (1-alpha) / a0;
            }
            float process (float input)
            {
                const float output = b0 * input + z1;
                z1 = b1 * input - a1 * output + z2; z2 = b2 * input - a2 * output;
                return output;
            }
        };
        std::array<Mode, 3> modes;
        float amount = 0, material = 0;
        void set (double rate, float size, float mat, float mix)
        {
            material = mat; amount = mix;
            const float q = 2.1f + mat * 3.8f;
            modes[0].set (rate, 132 - size*42, q);
            modes[1].set (rate, 238 - size*58, q*1.18f);
            modes[2].set (rate, 410 - size*105, q*0.86f);
        }
        float process (float input)
        {
            if (amount <= 0) return input;
            const float resonant = modes[0].process (input)*1.05f + modes[1].process (input)*0.72f
                                 + modes[2].process (input)*(0.35f + material*0.30f);
            return input*(1-amount*0.16f) + resonant*amount;
        }
    };

    std::vector<float> densePerformance (double rate, int blockSize)
    {
        GuitarProcessor processor;
        processor.setCurrentProgram (33);
        set (processor, "lowtuning", 4); set (processor, "doublefeel", 1);
        set (processor, "body", 1); set (processor, "coupling", 1);
        set (processor, "strum", 10); set (processor, "level", -12);
        processor.prepareToPlay (rate, blockSize);
        juce::MidiBuffer timeline;
        for (int time : { 0, 1031, 2099, 4221 })
            for (int note = 33; note < 105; ++note)
            {
                timeline.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) (82 + note % 40)), time);
                timeline.addEvent (juce::MidiMessage::noteOff (1, note), time + 1200);
            }
        for (int time : { 101, 504, 2015, 3591, 5203 })
        {
            timeline.addEvent (juce::MidiMessage::pitchWheel (1, 6000 + time % 4000), time);
            timeline.addEvent (juce::MidiMessage::controllerEvent (1, 1, time % 128), time);
            timeline.addEvent (juce::MidiMessage::channelPressureChange (1, time % 128), time);
        }
        timeline.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 700);
        timeline.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 6200);
        timeline.addEvent (juce::MidiMessage::allSoundOff (1), 8400);
        constexpr int total = 11000;
        const std::array<int, 5> changes { 57, 1500, 2800, 4501, 6900 };
        size_t change = 0;
        std::vector<float> output ((size_t) total * 2u);
        for (int position = 0; position < total;)
        {
            if (change < changes.size() && position == changes[change])
            {
                const float phase = (float) (change % 2u);
                set (processor, "body", phase); set (processor, "bodysize", 1-phase);
                set (processor, "material", phase); set (processor, "coupling", 1-phase);
                ++change;
            }
            int count = std::min (blockSize, total-position);
            if (change < changes.size()) count = std::min (count, changes[change]-position);
            juce::AudioBuffer<float> block (2, count); juce::MidiBuffer midi;
            midi.addEvents (timeline, position, count, -position);
            processor.processBlock (block, midi);
            for (int i = 0; i < count; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    output[(size_t) (position+i)*2u+(size_t) ch] = block.getSample (ch, i);
            position += count;
        }
        return output;
    }
}

TEST_CASE ("Guitar body static response remains compatible and dry is exact", "[guitar-resonance]")
{
    for (double rate : { 8000.0, 44100.0, 48000.0, 96000.0, 192000.0 })
        for (float amount : { 0.0f, 0.42f, 1.0f })
        {
            dsp::ModeledGuitarBody actual; ImmediateBody reference;
            actual.prepare (rate); actual.setCharacter (0.58f, 0.62f, amount);
            reference.set (rate, 0.58f, 0.62f, amount);
            float error = 0;
            for (int i = 0; i < 4096; ++i)
            {
                const float input = (float) std::sin ((double) i * 0.013) * 0.3f;
                error = std::max (error, std::abs (actual.process (input)-reference.process (input)));
            }
            CHECK (error < 1.0e-6f);
        }
}

TEST_CASE ("Guitar body edits ramp from the current resonant response", "[guitar-resonance]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int control = 0; control < 3; ++control)
        {
            dsp::ModeledGuitarBody actual, unchanged;
            ImmediateBody immediate;
            actual.prepare (rate); unchanged.prepare (rate);
            actual.setCharacter (0.1f, 0.1f, 1); unchanged.setCharacter (0.1f, 0.1f, 1);
            immediate.set (rate, 0.1f, 0.1f, 1);
            float step = 0, smooth = 0, later = 0;
            for (int i = 0; i < 16000; ++i)
            {
                if (i == 4096)
                {
                    const float size = control == 0 ? 0.9f : 0.1f;
                    const float material = control == 1 ? 0.9f : 0.1f;
                    const float amount = control == 2 ? 0.0f : 1.0f;
                    actual.setCharacter (size, material, amount); immediate.set (rate, size, material, amount);
                }
                const float input = (float) (std::sin (i*6.283185307179586*117/rate)*0.3);
                const float a = actual.process (input), b = unchanged.process (input), c = immediate.process (input);
                if (i == 4096) { smooth = std::abs (a-b); step = std::abs (c-b); }
                if (i > 5096) later = std::max (later, std::abs (a-b));
            }
            INFO (rate << " control=" << control << " first=" << smooth << " old=" << step);
            REQUIRE (step > 1.0e-7f);
            CHECK (smooth < step * 0.03f);
            CHECK (later > 0.001f);
        }
}

TEST_CASE ("Guitar control ramps finish on time and retarget from their current value", "[guitar-resonance]")
{
    for (int samples : { 80, 441, 480, 960, 1920 })
    {
        dsp::GuitarControlRamp ramp;
        ramp.set (0, samples, true);
        float error = 0;
        for (int i = 1; i <= samples; ++i)
        {
            ramp.set (1, samples); // Hosts commonly repeat the same target each callback.
            error = std::max (error, std::abs (ramp.next() - (float) i / (float) samples));
        }
        CHECK (error < 0.00005f);
        CHECK (std::abs (ramp.next() - 1.0f) <= 0.0f);
        ramp.set (0, samples);
        const float falling = ramp.next();
        ramp.set (1, samples);
        CHECK (std::abs (ramp.next() - (falling + (1-falling)/(float) samples)) < 1.0e-7f);
        ramp.set (0.42f, samples, true);
        CHECK (std::abs (ramp.next() - 0.42f) <= 0.0f);
    }
}

TEST_CASE ("Guitar body and coupling preparation clear unfinished transitions", "[guitar-resonance]")
{
    dsp::ModeledGuitarBody reusedBody, freshBody;
    dsp::ModeledGuitarBank reusedBank, freshBank;
    reusedBody.prepare (44100); reusedBank.prepare (44100);
    reusedBody.setCharacter (0, 0, 0); reusedBank.setCoupling (0);
    reusedBody.process (1); reusedBank.trigger (0, 40, {}); reusedBank.render();
    reusedBody.setCharacter (1, 1, 1); reusedBank.setCoupling (1);
    for (int i = 0; i < 37; ++i) { reusedBody.process (0); reusedBank.render(); }
    freshBody.setCharacter (1, 1, 1); freshBank.setCoupling (1);
    reusedBody.prepare (96000); freshBody.prepare (96000);
    reusedBank.prepare (96000); freshBank.prepare (96000);
    reusedBank.trigger (0, 40, {}); freshBank.trigger (0, 40, {});
    float bodyError = 0, bankError = 0;
    for (int i = 0; i < 4096; ++i)
    {
        const float input = (float) std::sin (i*0.013)*0.3f;
        bodyError = std::max (bodyError, std::abs (reusedBody.process (input)-freshBody.process (input)));
        const auto a = reusedBank.render(), b = freshBank.render();
        for (size_t string = 0; string < a.size(); ++string)
            bankError = std::max (bankError, std::abs (a[string]-b[string]));
    }
    CHECK (bodyError < 1.0e-6f);
    CHECK (bankError < 1.0e-6f);
}

TEST_CASE ("Guitar chord search retains its frozen voicing corpus", "[guitar-resonance]")
{
    // Fingerprint captured from the exhaustive pre-optimization search. Include every returned
    // pitch/string/fret, not audio hashes, so floating-point DSP does not obscure fingering changes.
    std::uint64_t hash = 14695981039346656037ull;
    auto mix = [&] (int value) { hash ^= (std::uint64_t) (value + 256); hash *= 1099511628211ull; };
    std::uint32_t seed = 731;
    dsp::GuitarFretboard fretboard;
    for (const auto& tuning : dsp::guitarTunings)
    {
        fretboard.setTuning (tuning);
        for (int history = 0; history < 3; ++history)
            for (int count : { 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 24, 32, 48, 72, 96, 128 })
            {
                std::array<int, 128> notes {};
                std::array<int, 6> previous {};
                for (size_t i = 0; i < previous.size(); ++i)
                    previous[i] = history == 0 ? -1 : (history == 1 ? (int) i : 24-(int) i);
                for (int i = 0; i < count; ++i)
                {
                    seed = seed * 1664525u + 1013904223u;
                    notes[(size_t) i] = count <= 6 ? tuning[(size_t) i] + (int) (seed % 13)
                                                  : 21 + (int) ((seed >> 8) % 88);
                }
                std::reverse (notes.begin(), notes.begin()+count);
                const auto result = fretboard.voicePlayableChord (notes.data(), count, previous);
                mix (result.valid ? 1 : 0); mix (result.count);
                for (int i = 0; i < result.count; ++i)
                {
                    const auto& note = result.notes[(size_t) i];
                    mix (note.midiNote); mix (note.stringIndex); mix (note.fret);
                }
            }
    }
    CHECK (hash == 3479977124379929792ull);
}

TEST_CASE ("Guitar coupling follows the ten millisecond energy-injection ramp", "[guitar-resonance]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        dsp::ModeledGuitarBank actual;
        std::array<dsp::ModeledGuitarString, 6> reference, abrupt;
        const auto tuning = dsp::GuitarFretboard::standardTuning;
        actual.prepare (rate); actual.setCoupling (0);
        for (size_t string = 0; string < tuning.size(); ++string)
            for (auto* bank : { &reference, &abrupt })
            {
                (*bank)[string].prepare (rate, 10);
                (*bank)[string].setTargetFrequency (dsp::guitarMidiFrequency (tuning[string]));
            }
        actual.trigger (0, 40, {});
        reference[0].trigger (dsp::guitarMidiFrequency (40), {});
        abrupt[0].trigger (dsp::guitarMidiFrequency (40), {});
        auto renderReference = [] (auto& strings, float coupling)
        {
            std::array<float, 6> output {};
            float sum = 0;
            for (size_t string = 0; string < strings.size(); ++string)
            { output[string] = strings[string].render(); sum += output[string]; }
            if (coupling > 0)
            {
                const float gain = coupling * 0.0035f;
                for (size_t string = 0; string < strings.size(); ++string)
                    strings[string].injectSympatheticEnergy ((sum - output[string])*gain);
            }
            return output;
        };
        const int rampSamples = (int) std::lround (rate*0.01);
        float error = 0, oldDifference = 0;
        for (int sample = 0; sample < 8000; ++sample)
        {
            if (sample == 1000) actual.setCoupling (1);
            if (sample == 4000) actual.setCoupling (0);
            const float expected = sample < 4000
                ? std::clamp ((float) (sample-999)/(float) rampSamples, 0.0f, 1.0f)
                : std::clamp (1.0f-(float) (sample-3999)/(float) rampSamples, 0.0f, 1.0f);
            const auto a = actual.render(), b = renderReference (reference, expected);
            const auto c = renderReference (abrupt, sample >= 1000 && sample < 4000 ? 1.0f : 0.0f);
            for (size_t string = 0; string < a.size(); ++string)
            {
                error = std::max (error, std::abs (a[string]-b[string]));
                oldDifference = std::max (oldDifference, std::abs (b[string]-c[string]));
            }
        }
        INFO (rate << " ramp error=" << error << " old abrupt difference=" << oldDifference);
        CHECK (error < 1.0e-6f);
        CHECK (oldDifference > 1.0e-5f);
    }
}

TEST_CASE ("Guitar body bypass does not freeze and resurrect an old resonant tail", "[guitar-resonance]")
{
    for (double rate : { 8000.0, 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        dsp::ModeledGuitarBody body; body.prepare (rate); body.setCharacter (1, 1, 1);
        body.process (0.8f);
        for (int i = 0; i < 25; ++i) body.process (0);
        body.setCharacter (1, 1, 0);
        for (int i = 0; i < (int) rate; ++i) body.process (0);
        body.setCharacter (1, 1, 1);
        float peak = 0;
        for (int i = 0; i < 2048; ++i) peak = std::max (peak, std::abs (body.process (0)));
        INFO (rate << " resurrected peak=" << peak);
        CHECK (peak < 1.0e-6f);
    }
}

TEST_CASE ("Guitar resonant automation stays finite under repeated extremes and reset", "[guitar-resonance]")
{
    for (double rate : { 8000.0, 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        dsp::ModeledGuitarBody body; body.prepare (rate); body.setCharacter (0, 0, 0);
        float peak = 0; bool finite = true;
        for (int i = 0; i < (int) rate; ++i)
        {
            if (i % 53 == 0) body.setCharacter ((float) (i%2), (float) (1-i%2), (float) (i%2));
            const float sample = body.process ((float) std::sin (i*0.033)*0.3f);
            finite &= std::isfinite (sample); peak = std::max (peak, std::abs (sample));
        }
        CHECK (finite); CHECK (peak < 2.0f);
        body.reset();
        CHECK (std::abs (body.process (0)) <= 0.0f);
    }
}

TEST_CASE_METHOD (ResonanceFixture, "Guitar dense MIDI resonance automation and panic are callback invariant", "[guitar-resonance]")
{
    for (double rate : { 44100.0, 96000.0, 192000.0 })
    {
        const auto small = densePerformance (rate, 64), large = densePerformance (rate, 511);
        float error = 0, peak = 0, afterPanic = 0; bool finite = true;
        for (size_t i = 0; i < small.size(); ++i)
        {
            finite &= std::isfinite (small[i]) && std::isfinite (large[i]);
            error = std::max (error, std::abs (small[i]-large[i]));
            peak = std::max (peak, std::abs (small[i]));
            if (i >= 8400u*2u) afterPanic = std::max (afterPanic, std::abs (small[i]));
        }
        INFO (rate << " error=" << error << " peak=" << peak);
        CHECK (finite); CHECK (error < 1.0e-6f); CHECK (peak > 0.001f); CHECK (peak < 1.0f);
        CHECK (afterPanic <= 0.0f);
    }
}

TEST_CASE_METHOD (ResonanceFixture, "Guitar dense chord callback timing diagnostic", "[.guitar-dense-benchmark]")
{
    for (int notes : { 6, 72 })
    {
        GuitarProcessor processor; processor.setCurrentProgram (33); processor.prepareToPlay (48000, 64);
        juce::AudioBuffer<float> block (2, 64); juce::MidiBuffer midi;
        std::vector<double> times;
        for (int iteration = 0; iteration < 40; ++iteration)
        {
            midi.clear();
            midi.addEvent (juce::MidiMessage::allSoundOff (1), 0);
            for (int index = 0; index < notes; ++index)
            {
                const int note = notes == 6 ? std::array<int, 6> {40,45,50,55,59,64}[(size_t) index] : 33+index;
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
            }
            const auto start = std::chrono::steady_clock::now();
            processor.processBlock (block, midi);
            times.push_back (std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now()-start).count());
        }
        std::sort (times.begin(), times.end());
        std::cout << "notes=" << notes << " callback_us_median=" << times[times.size()/2]
                  << " max=" << times.back() << " budget_us=" << 64.0/48000.0*1.0e6 << '\n';
    }
}
