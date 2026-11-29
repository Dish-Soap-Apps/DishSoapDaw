#include "dsp/VocalPitchAnalysis.h"
#include "dsp/VocalPitchRender.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

int main (int argc, char** argv)
{
    using namespace dishsoap::dsp::vocal;
    constexpr double sampleRate = 48000.0;
    constexpr double duration = 3.2;
    const int sampleCount = (int) std::lround (duration * sampleRate);
    juce::AudioBuffer<float> source (1, sampleCount);
    source.clear();

    double phase = 0.0;
    auto addVowel = [&] (double startSeconds, double endSeconds, double baseHz,
                         double vibratoSemitones, double driftSemitones)
    {
        const int start = (int) std::lround (startSeconds * sampleRate);
        const int end = (int) std::lround (endSeconds * sampleRate);
        for (int sample = start; sample < end; ++sample)
        {
            const double local = (sample - start) / sampleRate;
            const double progress = (double) (sample - start) / std::max (1, end - start);
            const double vibrato = vibratoSemitones
                * std::sin (2.0 * juce::MathConstants<double>::pi * 5.2 * local);
            const double drift = driftSemitones * (progress - 0.5);
            const double hz = baseHz * std::pow (2.0, (vibrato + drift) / 12.0);
            phase += 2.0 * juce::MathConstants<double>::pi * hz / sampleRate;
            const float edge = (float) std::min ({ 1.0, local / 0.025,
                (endSeconds - startSeconds - local) / 0.04 });
            float value = 0.0f;
            for (int harmonic = 1; harmonic <= 18; ++harmonic)
            {
                const float formant = std::exp (-0.5f * std::pow (((float) harmonic - 4.0f) / 2.1f, 2.0f))
                    + 0.62f * std::exp (-0.5f * std::pow (((float) harmonic - 10.0f) / 3.0f, 2.0f));
                value += formant * (float) std::sin (phase * harmonic) / 9.0f;
            }
            source.setSample (0, sample, edge * value);
        }
    };

    std::uint32_t noise = 0x564f4341u;
    auto addConsonant = [&] (double startSeconds, double endSeconds, float gain)
    {
        const int start = (int) std::lround (startSeconds * sampleRate);
        const int end = (int) std::lround (endSeconds * sampleRate);
        float previous = 0.0f;
        for (int sample = start; sample < end; ++sample)
        {
            noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
            const float white = (float) (noise & 0xffffu) / 32768.0f - 1.0f;
            const float high = white - previous * 0.82f;
            previous = white;
            source.setSample (0, sample, gain * high);
        }
    };

    addVowel (0.12, 0.92, 216.5, 0.22, 0.34);  // near A3, intentionally flat
    addConsonant (0.92, 1.10, 0.10f);
    addVowel (1.10, 1.88, 242.5, 0.30, -0.28); // near B3, intentionally flat
    addConsonant (1.88, 2.10, 0.075f);
    addVowel (2.10, 3.03, 258.0, 0.18, 0.48);  // near C4, drifting sharp

    Options analysisOptions;
    analysisOptions.frameSize = 2048;
    analysisOptions.hopSize = 384;
    analysisOptions.minHz = 90.0f;
    analysisOptions.maxHz = 520.0f;
    analysisOptions.clarityThreshold = 0.58f;
    analysisOptions.noteSplitSemitones = 0.85f;
    const auto analysis = analyse (source.getReadPointer (0), sampleCount,
                                   sampleRate, analysisOptions);
    if (analysis.notes.empty())
    {
        std::cerr << "Vocal analysis found no notes\n";
        return 2;
    }

    std::vector<CorrectionPoint> corrections;
    for (size_t noteIndex = 0; noteIndex < analysis.notes.size(); ++noteIndex)
    {
        const auto& note = analysis.notes[noteIndex];
        const float target = std::round (note.centerMidi);
        NoteEdit edit;
        edit.useTarget = true;
        edit.targetMidi = target;
        edit.pitchCenter = 1.0f;
        if (noteIndex == 0) { edit.drift = 0.65f; edit.modulation = 1.0f; }
        else if (noteIndex == 1) { edit.drift = 0.10f; edit.modulation = 0.25f; }
        else { edit.drift = 0.0f; edit.modulation = 0.80f; edit.formantSemitones = 1.8f; }
        for (const auto& point : note.curve)
            corrections.push_back ({ point.seconds,
                editedPitchAt (note, point.seconds, edit) - point.midi,
                edit.formantSemitones });
    }
    std::vector<ProtectedSpan> protectedSpans;
    for (const auto& span : analysis.unpitched)
        protectedSpans.push_back ({ span.startSeconds, span.endSeconds });

    RenderOptions renderOptions;
    renderOptions.controlBlockSamples = 96;
    renderOptions.parameterSmoothingMs = 22.0;
    renderOptions.protectionCrossfadeMs = 10.0;
    const auto corrected = renderPitchEnvelope (
        source, sampleRate, corrections, protectedSpans, renderOptions);

    juce::AudioBuffer<float> comparison (2, sampleCount);
    comparison.copyFrom (0, 0, source, 0, 0, sampleCount);
    comparison.copyFrom (1, 0, corrected, 0, 0, sampleCount);
    float peak = std::max (comparison.getMagnitude (0, 0, sampleCount),
                           comparison.getMagnitude (1, 0, sampleCount));
    comparison.applyGain (juce::Decibels::decibelsToGain (-2.0f)
                          / std::max (peak, 1.0e-6f));

    const auto requestedPath = argc > 1 ? juce::String::fromUTF8 (argv[1]) : juce::String();
    const juce::File output = requestedPath.isNotEmpty()
        ? (juce::File::isAbsolutePath (requestedPath) ? juce::File (requestedPath)
            : juce::File::getCurrentWorkingDirectory().getChildFile (requestedPath))
        : juce::File::getCurrentWorkingDirectory().getChildFile (
            "dish-soap-vocal-pitch-feasibility.wav");
    if (output.getParentDirectory().createDirectory().failed()) return 3;
    output.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (output.createOutputStream());
    if (stream == nullptr) return 4;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream,
        juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
            .withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (
            comparison, 0, sampleCount)) return 5;
    writer.reset();
    stream.reset();

    std::cout << output.getFullPathName() << "\n"
              << "Left: detected source. Right: note-centered correction.\n"
              << "Note 1 retains vibrato, note 2 is tightened, note 3 retains modulation with +1.8 formant.\n"
              << "Detected notes: " << analysis.notes.size()
              << ", protected unpitched spans: " << protectedSpans.size() << "\n";
    return 0;
}
