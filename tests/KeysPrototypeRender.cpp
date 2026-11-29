#include "dsp/KeyboardModels.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;

    struct NoteEvent
    {
        int sample = 0;
        int note = 60;
        bool on = true;
        float velocity = 0.8f;
    };

    void addNote (std::vector<NoteEvent>& events, double start, double duration,
                  int note, float velocity)
    {
        events.push_back ({ (int) std::lround (start * sampleRate), note, true, velocity });
        events.push_back ({ (int) std::lround ((start + duration) * sampleRate), note, false, 0.0f });
    }

    void addChord (std::vector<NoteEvent>& events, double start, double duration,
                   std::initializer_list<int> notes, float velocity)
    {
        int index = 0;
        for (const int note : notes)
        {
            addNote (events, start + (double) index * 0.012, duration, note,
                     std::clamp (velocity - (float) index * 0.018f, 0.1f, 1.0f));
            ++index;
        }
    }

    void sortEvents (std::vector<NoteEvent>& events)
    {
        std::stable_sort (events.begin(), events.end(), [] (const NoteEvent& a, const NoteEvent& b)
        {
            if (a.sample != b.sample) return a.sample < b.sample;
            return ! a.on && b.on; // release before retrigger at the same sample
        });
    }

    void renderFm (juce::AudioBuffer<float>& audio, double startSeconds, double durationSeconds,
                   const dishsoap::dsp::keys::FmPatch& patch,
                   std::vector<NoteEvent> events)
    {
        using dishsoap::dsp::keys::FmVoice;
        sortEvents (events);
        std::array<FmVoice, 24> voices;
        for (auto& voice : voices) voice.prepare (sampleRate);
        size_t eventIndex = 0, stealIndex = 0;
        std::array<float, 64> sideDelay {};
        int delayIndex = 0;
        const int startSample = (int) std::lround (startSeconds * sampleRate);
        const int samples = (int) std::lround (durationSeconds * sampleRate);

        for (int sample = 0; sample < samples; ++sample)
        {
            while (eventIndex < events.size() && events[eventIndex].sample <= sample)
            {
                const auto& event = events[eventIndex++];
                if (event.on)
                {
                    auto* target = (FmVoice*) nullptr;
                    for (auto& voice : voices)
                        if (! voice.isActive()) { target = &voice; break; }
                    if (target == nullptr)
                        target = &voices[stealIndex++ % voices.size()];
                    target->noteOn (event.note, event.velocity, patch);
                }
                else
                    for (auto& voice : voices)
                        if (voice.isActive() && voice.currentNote() == event.note)
                            voice.noteOff();
            }

            float mono = 0.0f;
            for (auto& voice : voices) mono += voice.next();
            mono = std::tanh (mono * 0.78f);
            const float delayed = sideDelay[(size_t) delayIndex];
            sideDelay[(size_t) delayIndex] = mono;
            delayIndex = (delayIndex + 1) % (int) sideDelay.size();
            audio.addSample (0, startSample + sample, mono * 0.93f + delayed * 0.07f);
            audio.addSample (1, startSample + sample, mono * 0.87f + delayed * 0.13f);
        }
    }

    void renderOrgan (juce::AudioBuffer<float>& audio, double startSeconds, double durationSeconds,
                      const dishsoap::dsp::keys::TonewheelPatch& patch,
                      std::vector<NoteEvent> events, double fastAtSeconds)
    {
        using namespace dishsoap::dsp::keys;
        sortEvents (events);
        std::array<TonewheelVoice, 24> voices;
        for (auto& voice : voices) voice.prepare (sampleRate);
        RotarySpeaker rotary;
        rotary.prepare (sampleRate);
        size_t eventIndex = 0, stealIndex = 0;
        double chorusPhase = 0.0;
        const int startSample = (int) std::lround (startSeconds * sampleRate);
        const int samples = (int) std::lround (durationSeconds * sampleRate);

        for (int sample = 0; sample < samples; ++sample)
        {
            while (eventIndex < events.size() && events[eventIndex].sample <= sample)
            {
                const auto& event = events[eventIndex++];
                if (event.on)
                {
                    auto* target = (TonewheelVoice*) nullptr;
                    for (auto& voice : voices)
                        if (! voice.isActive()) { target = &voice; break; }
                    if (target == nullptr)
                        target = &voices[stealIndex++ % voices.size()];
                    target->noteOn (event.note, event.velocity, patch);
                }
                else
                    for (auto& voice : voices)
                        if (voice.isActive() && voice.currentNote() == event.note)
                            voice.noteOff();
            }
            if (fastAtSeconds >= 0.0 && sample >= (int) std::lround (fastAtSeconds * sampleRate))
                rotary.setFast (true);

            float mono = 0.0f;
            for (auto& voice : voices) mono += voice.next ((float) chorusPhase);
            chorusPhase += twoPi * 5.6 / sampleRate;
            if (chorusPhase >= twoPi) chorusPhase -= twoPi;
            const auto stereo = rotary.process (std::tanh (mono * 0.82f));
            audio.addSample (0, startSample + sample, stereo[0]);
            audio.addSample (1, startSample + sample, stereo[1]);
        }
    }
}

int main (int argc, char** argv)
{
    using namespace dishsoap::dsp::keys;
    constexpr double durationSeconds = 49.0;
    const int totalSamples = (int) std::lround (durationSeconds * sampleRate);
    juce::AudioBuffer<float> audio (2, totalSamples);
    audio.clear();

    std::vector<NoteEvent> ep;
    addChord (ep, 0.25, 1.45, { 48, 55, 59, 64, 71 }, 0.68f); // Cmaj9
    addChord (ep, 2.00, 1.45, { 45, 52, 57, 60, 64 }, 0.78f); // Am7
    addChord (ep, 3.75, 1.45, { 41, 48, 53, 57, 64 }, 0.88f); // Fmaj9
    addChord (ep, 5.50, 1.55, { 43, 50, 53, 59, 64 }, 0.96f); // G13
    renderFm (audio, 1.0, 8.0, electricPianoPatch(), ep);

    std::vector<NoteEvent> mallet;
    const int malletNotes[] { 60, 64, 67, 72, 67, 64, 62, 65, 69, 74, 69, 65,
                              59, 62, 67, 71, 67, 62 };
    for (int i = 0; i < (int) std::size (malletNotes); ++i)
        addNote (mallet, 0.20 + i * 0.32, 0.24, malletNotes[i], 0.58f + 0.025f * (i % 5));
    renderFm (audio, 10.0, 6.5, malletPatch(), mallet);

    std::vector<NoteEvent> bells;
    const int bellNotes[] { 72, 79, 76, 84, 74, 81, 77, 86 };
    for (int i = 0; i < (int) std::size (bellNotes); ++i)
        addNote (bells, 0.25 + i * 0.72, 0.34, bellNotes[i], 0.58f + 0.05f * (i % 4));
    renderFm (audio, 17.5, 6.5, bellPatch(), bells);

    std::vector<NoteEvent> bass;
    const int bassNotes[] { 36, 36, 43, 46, 36, 48, 43, 41, 36, 39, 43, 34 };
    for (int i = 0; i < (int) std::size (bassNotes); ++i)
        addNote (bass, 0.18 + i * 0.43, 0.34, bassNotes[i], 0.72f + 0.025f * (i % 4));
    renderFm (audio, 25.0, 6.0, bassPatch(), bass);

    TonewheelPatch jazz;
    jazz.drawbars = { 0.82f, 0.0f, 0.72f, 0.48f, 0.0f, 0.22f, 0.0f, 0.0f, 0.08f };
    jazz.keyClick = 0.18f; jazz.percussion = 0.30f; jazz.chorusVibrato = 0.28f;
    std::vector<NoteEvent> jazzEvents;
    addChord (jazzEvents, 0.25, 1.35, { 48, 55, 59, 64 }, 0.72f);
    addChord (jazzEvents, 1.80, 1.35, { 50, 57, 60, 65 }, 0.76f);
    addChord (jazzEvents, 3.35, 1.35, { 52, 59, 62, 67 }, 0.80f);
    addChord (jazzEvents, 4.90, 1.45, { 43, 53, 59, 64 }, 0.84f);
    renderOrgan (audio, 32.0, 7.0, jazz, jazzEvents, -1.0);

    TonewheelPatch rock;
    rock.drawbars = { 1.0f, 0.55f, 1.0f, 0.9f, 0.45f, 0.72f, 0.25f, 0.20f, 0.36f };
    rock.keyClick = 0.30f; rock.percussion = 0.12f; rock.chorusVibrato = 0.12f;
    rock.outputGain = 0.18f;
    std::vector<NoteEvent> rockEvents;
    for (int beat = 0; beat < 14; ++beat)
    {
        const int root = beat < 4 ? 48 : beat < 8 ? 53 : beat < 11 ? 55 : 48;
        addChord (rockEvents, 0.18 + beat * 0.50, 0.38,
                  { root, root + 7, root + 12, root + 16 }, 0.82f + 0.01f * (beat % 4));
    }
    renderOrgan (audio, 40.0, 8.0, rock, rockEvents, 1.0);

    // Listening-file cleanup only: remove finite-section DC without changing
    // the raw model behavior pinned by DspTests.
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        float previousInput = 0.0f, previousOutput = 0.0f;
        auto* samples = audio.getWritePointer (channel);
        for (int sample = 0; sample < totalSamples; ++sample)
        {
            const float input = samples[sample];
            const float output = input - previousInput + 0.9993f * previousOutput;
            previousInput = input;
            previousOutput = output;
            samples[sample] = output;
        }
    }

    float peak = 0.0f;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        peak = std::max (peak, audio.getMagnitude (channel, 0, totalSamples));
    audio.applyGain (juce::Decibels::decibelsToGain (-1.0f) / std::max (peak, 1.0e-6f));
    audio.applyGainRamp (0, 960, 0.0f, 1.0f);
    audio.applyGainRamp (totalSamples - 4800, 4800, 1.0f, 0.0f);

    const auto requested = argc > 1 ? juce::String::fromUTF8 (argv[1]) : juce::String();
    const auto output = requested.isNotEmpty()
        ? (juce::File::isAbsolutePath (requested) ? juce::File (requested)
                                                  : juce::File::getCurrentWorkingDirectory().getChildFile (requested))
        : juce::File::getCurrentWorkingDirectory().getChildFile (
              "build/auditions/keys-feasibility/dish-soap-keys-feasibility.wav");
    if (output.getParentDirectory().createDirectory().failed()) return 1;
    output.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (output.createOutputStream());
    if (stream == nullptr) return 2;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream,
        juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
            .withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, totalSamples)) return 3;
    writer.reset();
    stream.reset();

    std::cout << output.getFullPathName() << "\n"
              << "Sections: FM EP 0:01, mallet 0:10, bell 0:17.5, bass 0:25, "
                 "tonewheel jazz/slow rotary 0:32, rock/fast rotary 0:40\n";
    return 0;
}
