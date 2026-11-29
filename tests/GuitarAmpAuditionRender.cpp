#include "effects/ampsim/AmpSim.h"
#include "instruments/guitar/Guitar.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 128;
    constexpr int performanceSamples = 12 * (int) sampleRate;
    constexpr int tailSamples = 2 * (int) sampleRate;
    constexpr int totalSamples = performanceSamples + tailSamples;

    struct TimedMidi
    {
        int sample = 0;
        juce::MidiMessage message;
    };

    struct Metrics
    {
        bool finite = true;
        float peak = 0.0f;
        double rms = 0.0;
        double dc = 0.0;
    };

    void addNote (std::vector<TimedMidi>& events, int start, int length,
                  int note, juce::uint8 velocity)
    {
        events.push_back ({ start, juce::MidiMessage::noteOn (1, note, velocity) });
        events.push_back ({ start + length, juce::MidiMessage::noteOff (1, note) });
    }

    void addChord (std::vector<TimedMidi>& events, int start, int length,
                   std::initializer_list<int> notes, juce::uint8 velocity)
    {
        for (const int note : notes)
            addNote (events, start, length, note, velocity);
    }

    std::vector<TimedMidi> makePerformance()
    {
        std::vector<TimedMidi> events;

        // 0:00-0:04 — exposed direct-picked line.
        constexpr std::array<int, 12> melody { 52, 55, 59, 64, 59, 55,
                                                50, 55, 59, 62, 59, 55 };
        for (int i = 0; i < (int) melody.size(); ++i)
            addNote (events, 6000 + i * 14000, 9800, melody[(size_t) i],
                     (juce::uint8) (82 + (i % 4) * 5));

        // 0:04-0:08 — open and extended strums, including the 8→6 voicing path.
        addChord (events, 4 * (int) sampleRate, 35000,
                  { 40, 43, 47, 50, 52, 55, 59, 64 }, 101);
        addChord (events, 5 * (int) sampleRate, 35000,
                  { 48, 52, 55, 60, 64 }, 96);
        addChord (events, 6 * (int) sampleRate, 35000,
                  { 43, 47, 50, 55, 59, 67 }, 103);
        addChord (events, 7 * (int) sampleRate, 35000,
                  { 38, 45, 50, 54, 57, 62 }, 105);

        // 0:08-0:12 — tight repeated power-chord/chug input.
        for (int step = 0; step < 32; ++step)
        {
            const int start = 8 * (int) sampleRate + step * 6000;
            const juce::uint8 velocity = (juce::uint8) (step % 4 == 0 ? 116 : 94);
            addChord (events, start, 3900, { 40, 47, 52 }, velocity);
        }

        std::stable_sort (events.begin(), events.end(), [] (const auto& a, const auto& b)
        {
            if (a.sample != b.sample)
                return a.sample < b.sample;
            return a.message.isNoteOff() && b.message.isNoteOn();
        });
        return events;
    }

    juce::AudioBuffer<float> renderGuitar()
    {
        dishsoap::GuitarProcessor guitar;
        guitar.prepareToPlay (sampleRate, blockSize);
        const auto events = makePerformance();
        size_t eventIndex = 0;

        juce::AudioBuffer<float> rendered (2, totalSamples);
        rendered.clear();
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            if (position == 0)
                guitar.setCurrentProgram (12); // Picked: Soft Pick
            else if (position == 4 * (int) sampleRate)
                guitar.setCurrentProgram (15); // Strum: Driving Up-Down
            else if (position == 8 * (int) sampleRate)
                guitar.setCurrentProgram (18); // Chug: Power Chords

            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            while (eventIndex < events.size() && events[eventIndex].sample < position + count)
            {
                if (events[eventIndex].sample >= position)
                    midi.addEvent (events[eventIndex].message,
                                   events[eventIndex].sample - position);
                ++eventIndex;
            }
            guitar.processBlock (block, midi);
            for (int channel = 0; channel < 2; ++channel)
                rendered.copyFrom (channel, position, block, channel, 0, count);
        }
        return rendered;
    }

    juce::AudioBuffer<float> renderAmp (const juce::AudioBuffer<float>& input, int program)
    {
        dishsoap::AmpSimProcessor amp;
        amp.setCurrentProgram (program);
        amp.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> rendered (2, input.getNumSamples());
        rendered.clear();
        juce::MidiBuffer noMidi;
        for (int position = 0; position < input.getNumSamples(); position += blockSize)
        {
            const int count = std::min (blockSize, input.getNumSamples() - position);
            juce::AudioBuffer<float> block (2, count);
            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, input, channel, position, count);
            amp.processBlock (block, noMidi);
            for (int channel = 0; channel < 2; ++channel)
                rendered.copyFrom (channel, position, block, channel, 0, count);
        }
        return rendered;
    }

    Metrics measure (const juce::AudioBuffer<float>& audio)
    {
        Metrics result;
        double sumSquares = 0.0, sum = 0.0;
        const int values = audio.getNumChannels() * performanceSamples;
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < performanceSamples; ++sample)
            {
                const float value = audio.getSample (channel, sample);
                result.finite = result.finite && std::isfinite (value);
                result.peak = std::max (result.peak, std::abs (value));
                sumSquares += (double) value * (double) value;
                sum += value;
            }
        result.rms = std::sqrt (sumSquares / (double) values);
        result.dc = sum / (double) values;
        return result;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        if (stream == nullptr)
            return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (
            stream,
            juce::AudioFormatWriterOptions()
                .withSampleRate (sampleRate)
                .withNumChannels (2)
                .withBitsPerSample (24));
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (
                                     audio, 0, audio.getNumSamples()))
            return false;
        writer.reset();
        stream.reset();
        return true;
    }

    juce::AudioBuffer<float> makeComparison (
        const std::array<std::pair<const char*, const juce::AudioBuffer<float>*>, 4>& renders)
    {
        constexpr int gap = (int) sampleRate / 2;
        juce::AudioBuffer<float> comparison (
            2, (int) renders.size() * totalSamples + ((int) renders.size() - 1) * gap);
        comparison.clear();
        int position = 0;
        for (const auto& render : renders)
        {
            for (int channel = 0; channel < 2; ++channel)
            {
                comparison.copyFrom (channel, position, *render.second, channel, 0, totalSamples);
                comparison.applyGainRamp (channel, position, 240, 0.0f, 1.0f);
                comparison.applyGainRamp (channel, position + totalSamples - 960,
                                          960, 1.0f, 0.0f);
            }
            position += totalSamples + gap;
        }
        return comparison;
    }

    juce::AudioBuffer<float> makePresetShowcase (const juce::AudioBuffer<float>& raw, bool metalOnly)
    {
        constexpr int excerpt = 3 * (int) sampleRate;
        constexpr int gap = (int) sampleRate / 4;
        dishsoap::AmpSimProcessor names;
        const int first = metalOnly ? 32 : 0;
        const int end = metalOnly ? 44 : names.getNumPrograms();
        const int count = end - first;
        juce::AudioBuffer<float> showcase (
            2, count * excerpt + (count - 1) * gap);
        showcase.clear();
        int destination = 0;
        for (int program = first; program < end; ++program)
        {
            const auto name = names.getProgramName (program);
            int source = 4 * (int) sampleRate;
            if (name.containsIgnoreCase ("clean") || name.containsIgnoreCase ("jazz")
                || name.containsIgnoreCase ("direct"))
                source = 0;
            else if (name.containsIgnoreCase ("metal") || name.containsIgnoreCase ("fuzz")
                     || name.containsIgnoreCase ("doom") || name.containsIgnoreCase ("bass")
                     || name.containsIgnoreCase ("rhythm"))
                source = 8 * (int) sampleRate;

            juce::AudioBuffer<float> input (2, excerpt);
            for (int channel = 0; channel < 2; ++channel)
                input.copyFrom (channel, 0, raw, channel, source, excerpt);
            const auto rendered = renderAmp (input, program);
            for (int channel = 0; channel < 2; ++channel)
            {
                showcase.copyFrom (channel, destination, rendered, channel, 0, excerpt);
                showcase.applyGainRamp (channel, destination, 240, 0.0f, 1.0f);
                showcase.applyGainRamp (channel, destination + excerpt - 960,
                                        960, 1.0f, 0.0f);
            }
            std::cout << program << ": " << name << "\n";
            destination += excerpt + gap;
        }
        return showcase;
    }

    juce::AudioBuffer<float> renderLowTuningPerformance()
    {
        constexpr int sectionSamples = 4 * (int) sampleRate;
        juce::AudioBuffer<float> output (2, sectionSamples * 4);
        output.clear();
        for (int tuning = 1; tuning <= 4; ++tuning)
        {
            dishsoap::GuitarProcessor guitar;
            guitar.setCurrentProgram (18); // Existing Power Chords program, no preset edits.
            auto* low = guitar.apvts.getParameter ("lowtuning");
            low->setValueNotifyingHost (low->convertTo0to1 ((float) tuning));
            guitar.prepareToPlay (sampleRate, blockSize);
            const int root = dishsoap::dsp::guitarTunings[(size_t) tuning + 3u][0];
            std::vector<TimedMidi> events;
            for (int step = 0; step < 16; ++step)
            {
                const int offset = step % 8 >= 6 ? 3 : 0;
                addChord (events, step * 9000, 2600,
                          { root + offset, root + offset + 7, root + offset + 12 },
                          (juce::uint8) (step % 4 == 0 ? 118 : 100));
            }
            for (int position = 0; position < sectionSamples; position += blockSize)
            {
                const int count = std::min (blockSize, sectionSamples - position);
                juce::AudioBuffer<float> block (2, count);
                juce::MidiBuffer midi;
                for (const auto& event : events)
                    if (event.sample >= position && event.sample < position + count)
                        midi.addEvent (event.message, event.sample - position);
                guitar.processBlock (block, midi);
                for (int channel = 0; channel < 2; ++channel)
                    output.copyFrom (channel, (tuning - 1) * sectionSamples + position,
                                     block, channel, 0, count);
            }
        }
        return output;
    }

    float db (double value)
    {
        return juce::Decibels::gainToDecibels ((float) value, -120.0f);
    }

    bool writeGuitarCharacterShowcase (const juce::File& directory)
    {
        constexpr int section = 4 * (int) sampleRate;
        juce::AudioBuffer<float> dryBank (2, section * 16), ampBank (2, section * 16);
        dryBank.clear(); ampBank.clear();
        for (int program = 20; program < 36; ++program)
        {
            dishsoap::GuitarProcessor guitar;
            guitar.setCurrentProgram (program);
            guitar.prepareToPlay (sampleRate, blockSize);
            const auto tuning = dishsoap::dsp::guitarTuningIndex (
                (int) guitar.apvts.getRawParameterValue ("tuning")->load(),
                (int) guitar.apvts.getRawParameterValue ("lowtuning")->load());
            const int root = dishsoap::dsp::guitarTunings[(size_t) tuning][0];
            juce::MidiBuffer timeline;
            for (int hit = 0; hit < 16; ++hit)
            {
                const int offset = hit % 8 >= 6 ? 3 : 0;
                const int length = program < 28 || program == 31 ? 3000 : 7600;
                const int firstNote = program >= 28 && program != 33
                    ? root + std::array<int, 8> { 12, 16, 19, 24, 28, 24, 19, 16 }[(size_t) hit % 8u]
                    : root + offset;
                const int notes = program < 28 || program == 33 ? 3 : 1;
                for (int voice = 0; voice < notes; ++voice)
                {
                    const int note = firstNote + std::array<int, 3> { 0, 7, 12 }[(size_t) voice];
                    timeline.addEvent (juce::MidiMessage::noteOn (1, note,
                        (juce::uint8) (hit % 4 == 0 ? 116 : 98)), hit * 9000);
                    timeline.addEvent (juce::MidiMessage::noteOff (1, note), hit * 9000 + length);
                }
            }
            juce::AudioBuffer<float> dry (2, section);
            dry.clear();
            for (int position = 0; position < section; position += blockSize)
            {
                const int count = std::min (blockSize, section - position);
                juce::AudioBuffer<float> block (2, count); juce::MidiBuffer midi;
                midi.addEvents (timeline, position, count, -position);
                guitar.processBlock (block, midi);
                for (int channel = 0; channel < 2; ++channel)
                    dry.copyFrom (channel, position, block, channel, 0, count);
            }
            const int ampProgram = program < 28 ? 32 : (program == 28 || program == 33 ? 3 : 0);
            const auto wet = renderAmp (dry, ampProgram);
            std::array<float, 2> peaks {};
            for (int type = 0; type < 2; ++type)
            {
                const auto& audio = type == 0 ? dry : wet;
                for (int channel = 0; channel < 2; ++channel)
                    for (int i = 0; i < section; ++i)
                    {
                        const float value = audio.getSample (channel, i);
                        if (! std::isfinite (value)) return false;
                        peaks[(size_t) type] = std::max (peaks[(size_t) type], std::abs (value));
                    }
                if (peaks[(size_t) type] < 0.001f || peaks[(size_t) type] >= 1.0f) return false;
                auto& bank = type == 0 ? dryBank : ampBank;
                for (int channel = 0; channel < 2; ++channel)
                {
                    const int offset = (program - 20) * section;
                    bank.copyFrom (channel, offset, audio, channel, 0, section);
                    bank.applyGainRamp (channel, offset + section - 480, 480, 1.0f, 0.0f);
                }
            }
            std::cout << (program - 20) * 4 << "s\t" << guitar.getProgramName (program)
                      << "\tDI peak=" << db (peaks[0]) << "\tAmp peak=" << db (peaks[1])
                      << "\tAmp program=" << ampProgram << std::endl;
        }
        return writeWav (directory.getChildFile ("new-presets-di.wav"), dryBank)
            && writeWav (directory.getChildFile ("new-presets-amped.wav"), ampBank);
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const bool verifyOnly = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--verify";
    const bool allPresets = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--all-presets";
    const bool showcaseMode = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--showcase";
    const bool metalShowcase = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--metal-showcase";
    const bool previewMode = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--ui-preview";
    const bool lowTuningShowcase = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--low-tuning-showcase";
    const bool guitarCharacter = argc > 1 && juce::String::fromUTF8 (argv[1]) == "--guitar-character-showcase";
    const auto requestedPath = argc > 1 && ! verifyOnly && ! allPresets && ! showcaseMode && ! previewMode && ! metalShowcase && ! lowTuningShowcase && ! guitarCharacter
        ? juce::String::fromUTF8 (argv[1]) : juce::String();
    const juce::File outputDirectory = requestedPath.isNotEmpty()
        ? (juce::File::isAbsolutePath (requestedPath)
               ? juce::File (requestedPath)
               : juce::File::getCurrentWorkingDirectory().getChildFile (requestedPath))
        : juce::File::getCurrentWorkingDirectory().getChildFile (
              guitarCharacter ? "build/auditions/guitar-character-2026-09-05" :
              lowTuningShowcase ? "build/auditions/guitar-low-tunings"
                               : "build/auditions/guitar-amp-qa");

    if (guitarCharacter)
    {
        if (outputDirectory.createDirectory().failed()) return 2;
        return writeGuitarCharacterShowcase (outputDirectory) ? 0 : 3;
    }

    if (lowTuningShowcase)
    {
        if (outputDirectory.createDirectory().failed()) return 2;
        const auto raw = renderLowTuningPerformance();
        const auto metal = renderAmp (raw, 32);
        for (const auto* audio : { &raw, &metal })
        {
            float peak = 0.0f;
            for (int channel = 0; channel < audio->getNumChannels(); ++channel)
                for (int sample = 0; sample < audio->getNumSamples(); ++sample)
                {
                    const float value = audio->getSample (channel, sample);
                    if (! std::isfinite (value)) return 3;
                    peak = std::max (peak, std::abs (value));
                }
            if (peak <= 0.001f || peak >= 1.0f) return 3;
            std::cout << (audio == &raw ? "Low-tuning DI" : "Low-tuning metal")
                      << " peak=" << db (peak) << " dBFS\n";
        }
        if (! writeWav (outputDirectory.getChildFile ("low-tunings-di.wav"), raw)
            || ! writeWav (outputDirectory.getChildFile ("low-tunings-metal.wav"), metal)) return 3;
        std::cout << "Four seconds each: Drop C, Drop B, Baritone B, Drop A\n"
                  << outputDirectory.getFullPathName() << '\n';
        return 0;
    }

    if (previewMode)
    {
        if (outputDirectory.createDirectory().failed()) return 2;
        dishsoap::AmpSimProcessor amp;
        amp.setCurrentProgram (32);
        amp.prepareToPlay (sampleRate, blockSize);
        std::unique_ptr<juce::AudioProcessorEditor> editor (amp.createEditor());
        for (const bool compact : { false, true })
        {
            if (compact) editor->setSize (960, 700);
            const auto screenshot = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
            const auto file = outputDirectory.getChildFile (compact ? "amp-audit-compact.png" : "amp-audit-editor.png");
            file.deleteFile();
            auto output = file.createOutputStream();
            juce::PNGImageFormat png;
            if (output == nullptr || ! png.writeImageToStream (screenshot, *output)) return 3;
            std::cout << file.getFullPathName() << std::endl;
        }
        return 0;
    }
    const auto raw = renderGuitar();
    if (showcaseMode || metalShowcase)
    {
        if (outputDirectory.createDirectory().failed())
            return 2;
        const auto showcase = makePresetShowcase (raw, metalShowcase);
        const auto file = outputDirectory.getChildFile (metalShowcase ? "amp-metal-rigs-showcase.wav" : "amp-preset-showcase.wav");
        if (! writeWav (file, showcase))
            return 3;
        std::cout << file.getFullPathName() << "\n";
        return 0;
    }
    if (allPresets)
    {
        dishsoap::AmpSimProcessor names;
        bool valid = true;
        float minimumRms = 0, maximumRms = -120, metalMin = 0, metalMax = -120;
        for (int program = 0; program < names.getNumPrograms(); ++program)
        {
            const auto audio = renderAmp (raw, program);
            const auto metrics = measure (audio);
            valid &= metrics.finite && metrics.peak < 1.0f && metrics.rms > 1.0e-5 && std::abs (metrics.dc) < .001;
            minimumRms = std::min (minimumRms, db (metrics.rms));
            maximumRms = std::max (maximumRms, db (metrics.rms));
            if (program >= 32 && program < 44)
            {
                metalMin = std::min (metalMin, db (metrics.rms));
                metalMax = std::max (metalMax, db (metrics.rms));
            }
            std::cout << program << "\t" << names.getProgramName (program)
                      << "\tpeak=" << db (metrics.peak)
                      << "\trms=" << db (metrics.rms)
                      << "\tdc=" << metrics.dc << std::endl;
        }
        std::cout << "Bank RMS spread=" << maximumRms - minimumRms
                  << " dB; new metal rigs=" << metalMax - metalMin << " dB" << std::endl;
        return valid && maximumRms - minimumRms < 3.75f && metalMax - metalMin < 1.0f ? 0 : 1;
    }
    const auto clean = renderAmp (raw, 0);  // Clean Combo
    const auto crunch = renderAmp (raw, 3); // Classic Crunch
    const auto metal = renderAmp (raw, 6);  // Modern Metal
    const std::array<std::pair<const char*, const juce::AudioBuffer<float>*>, 4> renders {{
        { "raw-di", &raw }, { "amp-clean", &clean },
        { "amp-crunch", &crunch }, { "amp-modern-metal", &metal } }};

    bool valid = true;
    std::array<float, 4> rmsDb {}, peakDb {};
    for (int i = 0; i < (int) renders.size(); ++i)
    {
        const auto metrics = measure (*renders[(size_t) i].second);
        rmsDb[(size_t) i] = db (metrics.rms);
        peakDb[(size_t) i] = db (metrics.peak);
        std::cout << renders[(size_t) i].first
                  << " peak=" << peakDb[(size_t) i] << " dBFS"
                  << " rms=" << rmsDb[(size_t) i] << " dBFS"
                  << " dc=" << metrics.dc << "\n";
        valid = valid && metrics.finite && metrics.peak > 0.001f
              && metrics.peak < 2.0f && metrics.rms > 1.0e-5
              && std::abs (metrics.dc) < 0.01;
    }

    const auto ampMinMax = std::minmax_element (rmsDb.begin() + 1, rmsDb.end());
    const float ampSpreadDb = *ampMinMax.second - *ampMinMax.first;
    std::cout << "amp RMS spread=" << ampSpreadDb << " dB\n";
    valid = valid && ampSpreadDb < 1.5f;
    const float cleanCrest = peakDb[1] - rmsDb[1];
    const float crunchCrest = peakDb[2] - rmsDb[2];
    const float metalCrest = peakDb[3] - rmsDb[3];
    std::cout << "crest clean=" << cleanCrest << " dB"
              << " crunch=" << crunchCrest << " dB"
              << " metal=" << metalCrest << " dB\n";
    valid = valid && cleanCrest > crunchCrest + 2.0f
          && crunchCrest > metalCrest + 1.0f;

    if (! verifyOnly)
    {
        if (outputDirectory.createDirectory().failed())
            return 2;
        for (const auto& render : renders)
            valid = writeWav (outputDirectory.getChildFile (
                                  juce::String (render.first) + ".wav"), *render.second)
                 && valid;
        const auto comparison = makeComparison (renders);
        valid = writeWav (outputDirectory.getChildFile ("guitar-amp-comparison.wav"),
                          comparison) && valid;
        std::cout << outputDirectory.getFullPathName() << "\n";
    }
    return valid ? 0 : 1;
}
