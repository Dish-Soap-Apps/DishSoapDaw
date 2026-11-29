#include "dsp/ModeledGuitar.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <vector>

namespace
{
    struct Event
    {
        int sample = 0;
        int bank = 0;
        dishsoap::dsp::FrettedNote note;
        dishsoap::dsp::GuitarArticulation articulation =
            dishsoap::dsp::GuitarArticulation::sustain;
        float velocity = 0.8f;
        std::uint32_t seed = 1;
    };
}

int main (int argc, char** argv)
{
    using namespace dishsoap::dsp;
    constexpr double sampleRate = 48000.0;
    constexpr float durationSeconds = 15.5f;
    const int totalSamples = (int) std::lround (sampleRate * durationSeconds);

    const auto requestedPath = argc > 1 ? juce::String::fromUTF8 (argv[1]) : juce::String();
    const juce::File output = requestedPath.isNotEmpty()
        ? (juce::File::isAbsolutePath (requestedPath)
               ? juce::File (requestedPath)
               : juce::File::getCurrentWorkingDirectory().getChildFile (requestedPath))
        : juce::File::getCurrentWorkingDirectory().getChildFile ("dish-soap-guitar-feasibility.wav");
    if (output.getParentDirectory().createDirectory().failed())
    {
        std::cerr << "Could not create output directory\n";
        return 1;
    }

    GuitarFretboard fretboard;
    std::vector<Event> events;
    std::uint32_t eventSeed = 0x47554954u;
    auto nextSeed = [&eventSeed]
    {
        eventSeed ^= eventSeed << 13;
        eventSeed ^= eventSeed >> 17;
        eventSeed ^= eventSeed << 5;
        return eventSeed;
    };

    auto addStrum = [&] (double seconds, std::initializer_list<int> notes,
                         StrumDirection direction, float spreadSeconds,
                         GuitarArticulation articulation, float velocity,
                         int bank, float variation)
    {
        const auto voicing = fretboard.voiceExactChord (notes.begin(), (int) notes.size());
        if (! voicing.valid)
            return false;
        const auto triggers = scheduleGuitarStrum (
            voicing, (int) std::lround (spreadSeconds * sampleRate),
            direction, variation, nextSeed());
        const int start = (int) std::lround (seconds * sampleRate);
        for (int i = 0; i < triggers.count; ++i)
        {
            const auto& trigger = triggers.triggers[(size_t) i];
            events.push_back ({ start + trigger.sampleOffset, bank, trigger.note,
                                articulation,
                                std::clamp (velocity * trigger.velocityScale, 0.05f, 1.0f),
                                nextSeed() });
        }
        return true;
    };

    // 0:00-0:04 — exposed clean E-minor arpeggios.
    const int eMinor[] { 40, 47, 52, 55, 59, 64 };
    const auto openEm = fretboard.voiceExactChord (eMinor, 6);
    if (! openEm.valid)
        return 2;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < openEm.count; ++i)
            events.push_back ({ (int) std::lround ((0.45 + pass * 1.75 + i * 0.245) * sampleRate),
                                0, openEm.notes[(size_t) i], GuitarArticulation::sustain,
                                0.64f + 0.045f * (float) i, nextSeed() });

    // 0:04-0:08 — open-position down/up chord movement.
    addStrum (4.10, { 40, 47, 52, 55, 59, 64 }, StrumDirection::down, 0.055f,
              GuitarArticulation::sustain, 0.78f, 0, 0.12f);
    addStrum (5.00, { 48, 52, 55, 60, 64 }, StrumDirection::up, 0.045f,
              GuitarArticulation::sustain, 0.72f, 0, 0.14f);
    addStrum (5.90, { 43, 47, 50, 55, 59, 67 }, StrumDirection::down, 0.060f,
              GuitarArticulation::sustain, 0.80f, 0, 0.12f);
    addStrum (6.80, { 50, 57, 62, 66 }, StrumDirection::up, 0.040f,
              GuitarArticulation::sustain, 0.74f, 0, 0.10f);
    addStrum (7.55, { 40, 47, 52, 55, 59, 64 }, StrumDirection::down, 0.070f,
              GuitarArticulation::harmonic, 0.66f, 0, 0.08f);

    // 0:08-0:11 — mono palm-muted alternate-picked E5 chugs.
    for (int step = 0; step < 24; ++step)
        addStrum (8.30 + step * 0.125, { 40, 47, 52 },
                  step % 2 == 0 ? StrumDirection::down : StrumDirection::up,
                  0.0045f, GuitarArticulation::palmMute,
                  step % 4 == 0 ? 0.92f : 0.72f, 0, 0.18f);

    // 0:11-0:15 — separate deterministic left/right performances. The second
    // bank is delayed and independently excited, not a copied stereo channel.
    for (int step = 0; step < 24; ++step)
    {
        const double time = 11.45 + step * 0.125;
        const auto direction = step % 2 == 0 ? StrumDirection::down : StrumDirection::up;
        addStrum (time, { 40, 47, 52 }, direction, 0.0042f,
                  GuitarArticulation::palmMute, step % 4 == 0 ? 0.95f : 0.76f,
                  0, 0.22f);
        addStrum (time + 0.014, { 40, 47, 52 }, direction, 0.0051f,
                  GuitarArticulation::palmMute, step % 4 == 0 ? 0.90f : 0.72f,
                  1, 0.28f);
    }
    addStrum (14.65, { 40, 47, 52, 55, 59, 64 }, StrumDirection::down, 0.052f,
              GuitarArticulation::sustain, 0.88f, 0, 0.12f);
    addStrum (14.664, { 40, 47, 52, 55, 59, 64 }, StrumDirection::down, 0.058f,
              GuitarArticulation::sustain, 0.82f, 1, 0.18f);

    std::sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
    {
        return a.sample < b.sample;
    });

    std::array<ModeledGuitarBank, 2> banks;
    std::array<ModeledGuitarBody, 2> bodies;
    for (int bank = 0; bank < 2; ++bank)
    {
        banks[(size_t) bank].prepare (sampleRate);
        banks[(size_t) bank].setCoupling (0.42f);
        bodies[(size_t) bank].prepare (sampleRate);
        bodies[(size_t) bank].setCharacter (0.58f, 0.62f, 0.48f);
    }

    juce::AudioBuffer<float> audio (2, totalSamples);
    audio.clear();
    size_t eventIndex = 0;
    for (int sample = 0; sample < totalSamples; ++sample)
    {
        while (eventIndex < events.size() && events[eventIndex].sample == sample)
        {
            const auto& event = events[eventIndex++];
            GuitarExcitation excitation;
            excitation.articulation = event.articulation;
            excitation.velocity = event.velocity;
            excitation.pickPosition = 0.16f + 0.035f * (float) event.note.stringIndex
                                    + (event.bank == 0 ? 0.0f : 0.025f);
            excitation.brightness = event.articulation == GuitarArticulation::palmMute
                                        ? 0.62f : 0.78f;
            excitation.decaySeconds = event.articulation == GuitarArticulation::palmMute
                                          ? 0.31f : 4.2f;
            excitation.pickupPosition = 0.105f + 0.012f * (float) event.note.stringIndex;
            excitation.pickupAmount = 0.68f;
            excitation.stiffness = 0.045f + 0.016f * (float) (5 - event.note.stringIndex);
            excitation.seed = event.seed;
            banks[(size_t) event.bank].trigger (
                event.note.stringIndex, event.note.midiNote, excitation);
        }

        float left = 0.0f, right = 0.0f;
        for (int bank = 0; bank < 2; ++bank)
        {
            float bankLeft = 0.0f, bankRight = 0.0f;
            const auto stringOutput = banks[(size_t) bank].render();
            for (int string = 0; string < 6; ++string)
            {
                const float stringPan = ((float) string - 2.5f) * 0.045f;
                const float pan = std::clamp (
                    stringPan + (bank == 0 ? -0.22f : 0.22f), -0.8f, 0.8f);
                const float angle = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
                bankLeft += stringOutput[(size_t) string] * std::cos (angle);
                bankRight += stringOutput[(size_t) string] * std::sin (angle);
            }
            const float mid = (bankLeft + bankRight) * 0.5f;
            const float bodyDelta = bodies[(size_t) bank].process (mid) - mid;
            left += bankLeft + bodyDelta;
            right += bankRight + bodyDelta;
        }
        audio.setSample (0, sample, left);
        audio.setSample (1, sample, right);
    }

    // Listening-only peak normalization; the model itself remains un-normalized
    // and the tests pin its raw bounds/decay.
    float peak = 0.0f;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        peak = std::max (peak, audio.getMagnitude (channel, 0, totalSamples));
    audio.applyGain (juce::Decibels::decibelsToGain (-1.0f) / std::max (1.0e-6f, peak));
    audio.applyGainRamp (0, std::min (960, totalSamples), 0.0f, 1.0f);
    audio.applyGainRamp (std::max (0, totalSamples - 4800), std::min (4800, totalSamples), 1.0f, 0.0f);

    output.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (output.createOutputStream());
    if (stream == nullptr)
        return 3;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (
        stream,
        juce::AudioFormatWriterOptions()
            .withSampleRate (sampleRate)
            .withNumChannels (2)
            .withBitsPerSample (24));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, totalSamples))
        return 4;
    writer.reset();
    stream.reset();

    std::cout << output.getFullPathName() << "\n";
    std::cout << "Sections: clean arpeggio 0:00, open strums 0:04, palm-muted chugs 0:08, "
                 "double-track 0:11\n";
    return 0;
}
