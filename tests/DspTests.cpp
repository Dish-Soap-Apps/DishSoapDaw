#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <cstring>

#include "dsp/Waveshaper.h"
#include "dsp/AntialiasedNonlinearity.h"
#include "dsp/BitCrusher.h"
#include "dsp/DelayLine.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/TrackModulation.h"
#include "dsp/Dynamics.h"
#include "dsp/FadeCurve.h"
#include "dsp/PanLaw.h"
#include "dsp/LookaheadLimiter.h"
#include "dsp/Biquad.h"
#include "dsp/PitchDetect.h"
#include "dsp/VocalPitchAnalysis.h"
#include "dsp/VocalPitchRender.h"
#include "dsp/VocalPitchValidation.h"
#include "dsp/KeyDetect.h"
#include "dsp/TempoDetect.h"
#include "dsp/Reverb.h"
#include "dsp/FdnReverb.h"
#include "dsp/Oscillator.h"
#include "dsp/StateVariableFilter.h"
#include "dsp/SampleVoice.h"
#include "dsp/SampleZoneMap.h"
#include "core/AudioEditOps.h"
#include "core/ExsImport.h"
#include "core/SfzImport.h"
#include "dsp/NoiseReduce.h"
#include "dsp/Lfo.h"
#include "dsp/GlitchEngine.h"
#include "dsp/RadioSimulator.h"
#include "dsp/StepSequencer.h"
#include "dsp/BeatPatternTiming.h"
#include "dsp/StepLocks.h"
#include "dsp/ModMatrix.h"
#include "dsp/ModeledGuitar.h"
#include "dsp/KeyboardModels.h"
#include "dsp/DynamicEq.h"
#include "dsp/UserWavetable.h"
#include "dsp/Vocoder.h"
#include "dsp/RealtimePitchShifter.h"
#include "dsp/ArpPattern.h"
#include "BatchProcessor.h"
#include "OfflineSpectrogram.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    std::vector<float> renderModeledString (double sampleRate, float frequency,
                                             dsp::GuitarExcitation excitation,
                                             float seconds = 0.8f)
    {
        dsp::ModeledGuitarString string;
        string.prepare (sampleRate);
        string.trigger (frequency, excitation);
        std::vector<float> output ((size_t) std::lround (sampleRate * seconds));
        for (auto& sample : output)
            sample = string.render();
        return output;
    }

    float estimatePeriodicFrequency (const std::vector<float>& signal, double sampleRate,
                                     float expectedFrequency)
    {
        const int start = (int) (sampleRate * 0.08);
        const int window = std::min ((int) signal.size() - start - 1,
                                     (int) (sampleRate * 0.25));
        const int expectedLag = (int) std::lround (sampleRate / expectedFrequency);
        int bestLag = expectedLag;
        double best = -std::numeric_limits<double>::infinity();
        for (int lag = std::max (2, expectedLag - 10); lag <= expectedLag + 10; ++lag)
        {
            double correlation = 0.0, energyA = 0.0, energyB = 0.0;
            for (int i = 0; i < window - lag; ++i)
            {
                const double a = signal[(size_t) (start + i)];
                const double b = signal[(size_t) (start + i + lag)];
                correlation += a * b;
                energyA += a * a;
                energyB += b * b;
            }
            correlation /= std::sqrt (std::max (1.0e-18, energyA * energyB));
            if (correlation > best)
            {
                best = correlation;
                bestLag = lag;
            }
        }
        return (float) sampleRate / (float) bestLag;
    }

    float windowRms (const std::vector<float>& signal, double sampleRate,
                     float startSeconds, float durationSeconds)
    {
        const int start = std::clamp ((int) (startSeconds * sampleRate), 0,
                                      std::max (0, (int) signal.size() - 1));
        const int end = std::clamp (start + (int) (durationSeconds * sampleRate),
                                    start + 1, (int) signal.size());
        double sum = 0.0;
        for (int i = start; i < end; ++i)
            sum += signal[(size_t) i] * signal[(size_t) i];
        return (float) std::sqrt (sum / (double) (end - start));
    }

    float differenceRms (const std::vector<float>& a, const std::vector<float>& b,
                         int sampleCount)
    {
        const int count = std::min ({ sampleCount, (int) a.size(), (int) b.size() });
        double sum = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double difference = (double) a[(size_t) i] - (double) b[(size_t) i];
            sum += difference * difference;
        }
        return count > 0 ? (float) std::sqrt (sum / (double) count) : 0.0f;
    }

    float derivativeRms (const std::vector<float>& signal, int sampleCount)
    {
        const int count = std::min (sampleCount, (int) signal.size());
        double sum = 0.0;
        for (int i = 1; i < count; ++i)
        {
            const double difference = (double) signal[(size_t) i]
                                    - (double) signal[(size_t) (i - 1)];
            sum += difference * difference;
        }
        return count > 1 ? (float) std::sqrt (sum / (double) (count - 1)) : 0.0f;
    }
}

TEST_CASE ("Modeled guitar string is deterministic, bounded and sample-rate stable")
{
    dsp::GuitarExcitation excitation;
    excitation.seed = 0x12345678u;
    excitation.velocity = 0.82f;
    excitation.pickPosition = 0.23f;

    for (const double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto first = renderModeledString (sampleRate, 110.0f, excitation);
        const auto second = renderModeledString (sampleRate, 110.0f, excitation);
        REQUIRE (first.size() == second.size());
        CHECK (first == second);
        CHECK (std::all_of (first.begin(), first.end(), [] (float sample)
        {
            return std::isfinite (sample);
        }));
        float peak = 0.0f;
        for (const float sample : first)
            peak = std::max (peak, std::abs (sample));
        CHECK (peak < 1.1f);
        CHECK (estimatePeriodicFrequency (first, sampleRate, 110.0f)
               == Approx (110.0f).margin (0.8f));
    }
}

TEST_CASE ("Modeled guitar articulations change pitch and decay as intended")
{
    dsp::GuitarExcitation sustained;
    sustained.seed = 77u;
    sustained.decaySeconds = 4.0f;

    auto muted = sustained;
    muted.articulation = dsp::GuitarArticulation::palmMute;
    auto dead = sustained;
    dead.articulation = dsp::GuitarArticulation::deadNote;
    const auto sustainAudio = renderModeledString (48000.0, 110.0f, sustained, 1.0f);
    const auto muteAudio = renderModeledString (48000.0, 110.0f, muted, 1.0f);
    const auto deadAudio = renderModeledString (48000.0, 110.0f, dead, 1.0f);
    CHECK (windowRms (muteAudio, 48000.0, 0.55f, 0.12f)
           < windowRms (sustainAudio, 48000.0, 0.55f, 0.12f) * 0.25f);
    CHECK (windowRms (deadAudio, 48000.0, 0.24f, 0.08f)
           < windowRms (muteAudio, 48000.0, 0.24f, 0.08f) * 0.35f);

    auto harmonic = sustained;
    harmonic.articulation = dsp::GuitarArticulation::harmonic;
    const auto harmonicAudio = renderModeledString (48000.0, 110.0f, harmonic);
    CHECK (estimatePeriodicFrequency (harmonicAudio, 48000.0, 220.0f)
           == Approx (220.0f).margin (1.6f));

    dsp::ModeledGuitarString sliding;
    sliding.prepare (48000.0);
    sliding.trigger (110.0f, sustained);
    for (int i = 0; i < 9600; ++i)
        static_cast<void> (sliding.render());
    sliding.articulateLegato (146.832f, dsp::GuitarLegatoGesture::slide, 0.8f, 60.0f);
    for (int i = 0; i < 12000; ++i)
        static_cast<void> (sliding.render());
    std::vector<float> settledSlide (24000);
    for (auto& sample : settledSlide)
        sample = sliding.render();
    CHECK (estimatePeriodicFrequency (settledSlide, 48000.0, 146.832f)
           == Approx (146.832f).margin (1.2f));

    sliding.articulateLegato (164.814f, dsp::GuitarLegatoGesture::hammerOn, 0.78f);
    std::vector<float> hammered (12000);
    for (auto& sample : hammered)
        sample = sliding.render();
    CHECK (estimatePeriodicFrequency (hammered, 48000.0, 164.814f)
           == Approx (164.814f).margin (1.4f));

    sliding.articulateLegato (146.832f, dsp::GuitarLegatoGesture::pullOff, 0.7f);
    std::vector<float> pulled (12000);
    for (auto& sample : pulled)
        sample = sliding.render();
    CHECK (estimatePeriodicFrequency (pulled, 48000.0, 146.832f)
           == Approx (146.832f).margin (1.2f));
}

TEST_CASE ("Modeled guitar palm contact responds continuously to pressure, position and pick hardness")
{
    dsp::GuitarExcitation loose;
    loose.seed = 0x50414c4du;
    loose.articulation = dsp::GuitarArticulation::palmMute;
    loose.velocity = 0.86f;
    loose.decaySeconds = 1.0f;
    loose.palmPressure = 0.22f;
    loose.palmPosition = 0.055f;
    loose.pickHardness = 0.35f;

    auto tight = loose;
    tight.palmPressure = 0.94f;
    const auto looseAudio = renderModeledString (48000.0, 82.407f, loose, 0.8f);
    const auto tightAudio = renderModeledString (48000.0, 82.407f, tight, 0.8f);
    CHECK (windowRms (tightAudio, 48000.0, 0.34f, 0.12f)
           < windowRms (looseAudio, 48000.0, 0.34f, 0.12f));
    CHECK (windowRms (tightAudio, 48000.0, 0.0f, 0.025f) > 0.001f);
    CHECK (estimatePeriodicFrequency (tightAudio, 48000.0, 82.407f)
           == Approx (82.407f).margin (1.0f));

    auto fartherFromBridge = tight;
    fartherFromBridge.palmPosition = 0.21f;
    const auto movedContact = renderModeledString (
        48000.0, 82.407f, fartherFromBridge, 0.8f);
    CHECK (differenceRms (tightAudio, movedContact, 12000) > 1.0e-4f);

    auto softPick = tight;
    softPick.pickHardness = 0.05f;
    auto hardPick = tight;
    hardPick.pickHardness = 0.98f;
    const auto softAudio = renderModeledString (48000.0, 82.407f, softPick, 0.12f);
    const auto hardAudio = renderModeledString (48000.0, 82.407f, hardPick, 0.12f);
    CHECK (derivativeRms (hardAudio, 480) > derivativeRms (softAudio, 480));
}

TEST_CASE ("Modeled guitar pickup and body stages are exactly bypassable")
{
    dsp::GuitarExcitation base;
    base.seed = 991u;
    base.pickupAmount = 0.0f;
    base.pickupPosition = 0.04f;
    const auto bypassA = renderModeledString (48000.0, 146.832f, base);
    base.pickupPosition = 0.46f;
    const auto bypassB = renderModeledString (48000.0, 146.832f, base);
    CHECK (bypassA == bypassB);

    base.pickupAmount = 0.82f;
    base.pickupPosition = 0.13f;
    base.stiffness = 0.12f;
    const auto modeled = renderModeledString (48000.0, 146.832f, base);
    CHECK (modeled != bypassA);
    CHECK (std::all_of (modeled.begin(), modeled.end(), [] (float sample)
    {
        return std::isfinite (sample) && std::abs (sample) <= 1.5f;
    }));

    dsp::ModeledGuitarBody body;
    body.prepare (48000.0);
    body.setCharacter (0.6f, 0.5f, 0.0f);
    for (const float input : { -0.75f, -0.2f, 0.0f, 0.37f, 0.9f })
        CHECK (std::abs (body.process (input) - input) < 1.0e-12f);

    body.setCharacter (0.6f, 0.5f, 0.72f);
    float difference = 0.0f;
    bool bodyFinite = true;
    for (int i = 0; i < 4096; ++i)
    {
        const float input = i == 0 ? 1.0f : 0.0f;
        const float output = body.process (input);
        bodyFinite = bodyFinite && std::isfinite (output);
        difference += std::abs (output - input);
    }
    CHECK (bodyFinite);
    CHECK (difference > 0.1f);
}

TEST_CASE ("Modeled guitar sympathetic coupling excites other tuned strings safely")
{
    dsp::ModeledGuitarBank isolated, coupled;
    isolated.prepare (48000.0);
    coupled.prepare (48000.0);
    coupled.setCoupling (0.55f);

    dsp::GuitarExcitation excitation;
    excitation.seed = 42u;
    excitation.velocity = 0.85f;
    isolated.trigger (0, 40, excitation);
    coupled.trigger (0, 40, excitation);

    double isolatedOtherEnergy = 0.0, coupledOtherEnergy = 0.0;
    float coupledPeak = 0.0f;
    bool allFinite = true;
    for (int sample = 0; sample < 24000; ++sample)
    {
        const auto dry = isolated.render();
        const auto sympathetic = coupled.render();
        for (int string = 1; string < 6; ++string)
        {
            isolatedOtherEnergy += dry[(size_t) string] * dry[(size_t) string];
            coupledOtherEnergy += sympathetic[(size_t) string] * sympathetic[(size_t) string];
        }
        for (const float value : sympathetic)
        {
            allFinite = allFinite && std::isfinite (value);
            coupledPeak = std::max (coupledPeak, std::abs (value));
        }
    }
    CHECK (allFinite);
    CHECK (isolatedOtherEnergy == Approx (0.0));
    CHECK (coupledOtherEnergy > 1.0e-8);
    CHECK (coupledPeak < 1.5f);
}

TEST_CASE ("Guitar fret allocation is playable and deterministic")
{
    const int eMinor[] { 40, 47, 52, 55, 59, 64 };
    dsp::GuitarFretboard fretboard;
    const auto first = fretboard.voiceExactChord (eMinor, 6);
    const auto second = fretboard.voiceExactChord (eMinor, 6);
    REQUIRE (first.valid);
    REQUIRE (first.count == 6);
    int previousString = -1;
    for (int i = 0; i < first.count; ++i)
    {
        const auto& note = first.notes[(size_t) i];
        CHECK (note.stringIndex > previousString);
        CHECK (note.fret >= 0);
        CHECK (note.fret <= 24);
        CHECK (dsp::GuitarFretboard::standardTuning[(size_t) note.stringIndex] + note.fret
               == note.midiNote);
        CHECK (note.stringIndex == second.notes[(size_t) i].stringIndex);
        CHECK (note.fret == second.notes[(size_t) i].fret);
        previousString = note.stringIndex;
    }

    const int impossible[] { 30, 31, 32 };
    CHECK_FALSE (fretboard.voiceExactChord (impossible, 3).valid);

    fretboard.setTuning ({ 38, 45, 50, 55, 59, 64 });
    const int dropD[] { 38, 45, 50 };
    const auto dropVoicing = fretboard.voiceExactChord (dropD, 3);
    REQUIRE (dropVoicing.valid);
    CHECK (dropVoicing.notes[0].stringIndex == 0);
    CHECK (dropVoicing.notes[0].fret == 0);
}

TEST_CASE ("Guitar strums preserve physical order and bounded timing")
{
    const int chord[] { 40, 47, 52, 55, 59, 64 };
    const auto voicing = dsp::GuitarFretboard().voiceExactChord (chord, 6);
    REQUIRE (voicing.valid);

    const auto down = dsp::scheduleGuitarStrum (
        voicing, 960, dsp::StrumDirection::down, 0.35f, 12u);
    const auto up = dsp::scheduleGuitarStrum (
        voicing, 960, dsp::StrumDirection::up, 0.35f, 12u);
    REQUIRE (down.count == 6);
    REQUIRE (up.count == 6);
    for (int i = 0; i < down.count; ++i)
    {
        CHECK (down.triggers[(size_t) i].note.stringIndex == i);
        CHECK (up.triggers[(size_t) i].note.stringIndex == 5 - i);
        CHECK (down.triggers[(size_t) i].sampleOffset >= 0);
        CHECK (down.triggers[(size_t) i].sampleOffset <= 965);
        if (i > 0)
        {
            CHECK (down.triggers[(size_t) i].sampleOffset
                   > down.triggers[(size_t) (i - 1)].sampleOffset);
            CHECK (up.triggers[(size_t) i].sampleOffset
                   > up.triggers[(size_t) (i - 1)].sampleOffset);
        }
    }
}

TEST_CASE ("Oversized Guitar chords reduce to deterministic playable six-string voicings")
{
    const int extended[] { 40, 43, 47, 50, 52, 55, 59, 64 };
    const int reversed[] { 64, 59, 55, 52, 50, 47, 43, 40 };
    dsp::GuitarFretboard fretboard;
    const auto first = fretboard.voicePlayableChord (extended, 8);
    const auto reordered = fretboard.voicePlayableChord (reversed, 8);
    REQUIRE (first.valid);
    REQUIRE (first.count == 6);
    REQUIRE (reordered.valid);
    CHECK (first.notes[0].midiNote == 40);
    CHECK (first.notes[5].midiNote == 64);
    for (int i = 0; i < first.count; ++i)
    {
        const auto& note = first.notes[(size_t) i];
        CHECK (note.stringIndex == i);
        CHECK (note.fret >= 0);
        CHECK (note.fret <= 24);
        CHECK (note.midiNote == reordered.notes[(size_t) i].midiNote);
        CHECK (note.stringIndex == reordered.notes[(size_t) i].stringIndex);
        CHECK (note.fret == reordered.notes[(size_t) i].fret);
    }

    const int upperCluster[] { 65, 66, 67, 68, 69, 70 };
    const auto reducedCluster = fretboard.voicePlayableChord (upperCluster, 6);
    REQUIRE (reducedCluster.valid);
    CHECK (reducedCluster.count == 5);
}

TEST_CASE ("Batch processing preserves operation order and honours cancellation")
{
    juce::AudioBuffer<float> input (1, 6);
    input.clear();
    input.setSample (0, 1, 0.5f);
    input.setSample (0, 2, -0.25f);
    input.setSample (0, 3, 0.25f);
    input.setSample (0, 4, -0.5f);

    SECTION ("an ordered chain may change both samples and duration")
    {
        const std::vector<BatchOperation> chain {
            BatchOperation::invertPhase,
            BatchOperation::gainDown3,
            BatchOperation::trimSilence
        };
        REQUIRE (applyBatchChain (input, 48000.0, chain));
        REQUIRE (input.getNumSamples() == 4);
        const float down3 = juce::Decibels::decibelsToGain (-3.0f);
        CHECK (input.getSample (0, 0) == Approx (-0.5f * down3).margin (1.0e-6f));
        CHECK (input.getSample (0, 3) == Approx (0.5f * down3).margin (1.0e-6f));
    }

    SECTION ("cancellation stops before the next operation")
    {
        int checks = 0;
        const std::vector<BatchOperation> chain {
            BatchOperation::invertPhase,
            BatchOperation::gainUp3
        };
        CHECK_FALSE (applyBatchChain (input, 48000.0, chain,
            [&checks] { return checks++ > 0; }));
        CHECK (input.getSample (0, 1) == Approx (-0.5f));
    }
}

TEST_CASE ("Batch outputs are collision-safe and atomically encoded")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("dish-soap-batch-test", {}, true);
    REQUIRE (folder.createDirectory().wasOk());

    const auto source = folder.getChildFile ("vocal take.aif");
    std::set<juce::String> reserved;
    const auto first = makeBatchDestination (
        source, folder, "_clean", BatchOutputFormat::wav24, reserved);
    const auto second = makeBatchDestination (
        source, folder, "_clean", BatchOutputFormat::wav24, reserved);
    CHECK (first.getFileName() == "vocal take_clean.wav");
    CHECK (second.getFileName() == "vocal take_clean 2.wav");

    juce::AudioBuffer<float> audio (2, 128);
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        audio.setSample (0, i, (float) i / 256.0f);
        audio.setSample (1, i, (float) -i / 256.0f);
    }
    juce::String error;
    REQUIRE (writeBatchAudioFile (
        audio, 48000.0, first, BatchOutputFormat::wav24, error));
    CHECK (error.isEmpty());
    CHECK (first.existsAsFile());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (first));
    REQUIRE (reader != nullptr);
    CHECK (reader->sampleRate == Approx (48000.0));
    CHECK (reader->numChannels == 2);
    CHECK (reader->lengthInSamples == 128);

    const auto flac = makeBatchDestination (
        source, folder, {}, BatchOutputFormat::flac24, reserved);
    CHECK (flac.getFileName() == "vocal take_processed.flac");
    REQUIRE (writeBatchAudioFile (
        audio, 48000.0, flac, BatchOutputFormat::flac24, error));
    std::unique_ptr<juce::AudioFormatReader> flacReader (formats.createReaderFor (flac));
    REQUIRE (flacReader != nullptr);
    CHECK (flacReader->sampleRate == Approx (48000.0));
    CHECK (flacReader->numChannels == 2);
    CHECK (flacReader->lengthInSamples == 128);

    CHECK (folder.deleteRecursively());
}

TEST_CASE ("Offline spectrogram maps file time and log frequency without changing audio")
{
    constexpr double sampleRate = 48000.0;
    constexpr int samples = 16384;
    juce::AudioBuffer<float> audio (1, samples);
    for (int i = 0; i < samples; ++i)
        audio.setSample (0, i, (float) (0.8 * std::sin (
            juce::MathConstants<double>::twoPi * 1000.0 * (double) i / sampleRate)));
    const auto originalSample = audio.getSample (0, 4321);

    const auto result = renderOfflineSpectrogram (
        audio, sampleRate, 64, 96, 0.1, 0.9);
    REQUIRE (result.isValid());
    CHECK_FALSE (result.cancelled);
    CHECK (result.viewStart == Approx (0.1));
    CHECK (result.viewEnd == Approx (0.9));
    CHECK (spectrogramFrequencyForRow (
        0, result.height, result.minFrequency, result.maxFrequency)
        == Approx (result.maxFrequency));
    CHECK (spectrogramFrequencyForRow (
        result.height - 1, result.height, result.minFrequency, result.maxFrequency)
        == Approx (result.minFrequency));

    auto nearestRow = [&result] (double target)
    {
        int best = 0;
        double bestDistance = std::numeric_limits<double>::max();
        for (int y = 0; y < result.height; ++y)
        {
            const double frequency = spectrogramFrequencyForRow (
                y, result.height, result.minFrequency, result.maxFrequency);
            const double distance = std::abs (frequency - target);
            if (distance < bestDistance) { bestDistance = distance; best = y; }
        }
        return best;
    };
    auto rowMean = [&result] (int y)
    {
        double sum = 0.0;
        for (int x = 0; x < result.width; ++x)
            sum += result.levelAt (x, y);
        return sum / (double) result.width;
    };
    CHECK (rowMean (nearestRow (1000.0)) > rowMean (nearestRow (8000.0)) + 0.45);
    CHECK (audio.getSample (0, 4321) == Approx (originalSample));

    int cancellationChecks = 0;
    const auto cancelled = renderOfflineSpectrogram (
        audio, sampleRate, 64, 96, 0.0, 1.0,
        [&cancellationChecks] { return cancellationChecks++ > 1; });
    CHECK (cancelled.cancelled);
    CHECK_FALSE (cancelled.isValid());
}

TEST_CASE ("SFZ import inherits headers and maps keys, velocity, tuning, gain, and round robin")
{
    const auto parsed = parseSfz (R"SFZ(
        // Paths may contain spaces and use a control default.
        <control> default_path=Samples and Layers
        <global> lovel=12 hivel=118 volume=-3.5
        <group> lokey=C3 hikey=B3 pitch_keycenter=C4 seq_length=2
        <region> sample=Round Robin 01.wav seq_position=1 tune=-12
        <region> sample="Round Robin 02.wav" seq_position=2 tune=8
        <group> key=Db4
        <region> sample=Accent.wav lovel=100 transpose=-12
        <region> hikey=10 // missing sample is reported, not imported
    )SFZ");

    CHECK (parsed.defaultPath == "Samples and Layers");
    REQUIRE (parsed.regions.size() == 3);
    CHECK (parsed.regionsWithoutSamples == 1);

    const auto& first = parsed.regions[0];
    CHECK (first.samplePath == "Round Robin 01.wav");
    CHECK (first.mapping.keyLow == 48);
    CHECK (first.mapping.keyHigh == 59);
    CHECK (first.mapping.rootNote == 60);
    CHECK (first.mapping.velocityLow == 12);
    CHECK (first.mapping.velocityHigh == 118);
    CHECK (first.mapping.tuneSemitones == Approx (-0.12f));
    CHECK (first.mapping.gainDb == Approx (-3.5f));
    CHECK (first.mapping.roundRobinGroup == 1);
    CHECK (first.sequencePosition == 1);

    CHECK (parsed.regions[1].samplePath == "Round Robin 02.wav");
    CHECK (parsed.regions[1].mapping.roundRobinGroup == 1);
    CHECK (parsed.regions[1].sequencePosition == 2);

    const auto& accent = parsed.regions[2];
    CHECK (accent.mapping.keyLow == 61);
    CHECK (accent.mapping.keyHigh == 61);
    CHECK (accent.mapping.rootNote == 61);
    CHECK (accent.mapping.velocityLow == 100);
    CHECK (accent.mapping.tuneSemitones == Approx (-12.0f));
    CHECK (accent.mapping.roundRobinGroup == 0);
}

TEST_CASE ("SFZ import clamps malformed ranges and strips block comments")
{
    const auto parsed = parseSfz (R"SFZ(
        /* ignored header-like text: <region> sample=wrong.wav */
        <region> sample=ok.wav lokey=100 hikey=20 lovel=127 hivel=1
                 pitch_keycenter=999 volume=99 tune=9000
    )SFZ");
    REQUIRE (parsed.regions.size() == 1);
    const auto& mapping = parsed.regions.front().mapping;
    CHECK (mapping.keyLow == 20);
    CHECK (mapping.keyHigh == 100);
    CHECK (mapping.velocityLow == 1);
    CHECK (mapping.velocityHigh == 127);
    CHECK (mapping.rootNote == 127);
    CHECK (mapping.gainDb == Approx (24.0f));
    CHECK (mapping.tuneSemitones == Approx (48.0f));
}

namespace
{
    void exsWriteU32 (std::vector<std::uint8_t>& bytes, size_t offset,
                      std::uint32_t value, bool bigEndian)
    {
        for (int i = 0; i < 4; ++i)
        {
            const int shift = bigEndian ? (3 - i) * 8 : i * 8;
            bytes[offset + (size_t) i] = (std::uint8_t) (value >> shift);
        }
    }

    void exsAppendBlock (std::vector<std::uint8_t>& file, bool bigEndian,
                         std::uint8_t type, int index, const juce::String& name,
                         const std::vector<std::uint8_t>& content)
    {
        const auto start = file.size();
        file.resize (start + 84 + content.size(), 0);
        file[start] = bigEndian ? 0 : 1;
        file[start + 3] = type;
        exsWriteU32 (file, start + 4, (std::uint32_t) content.size(), bigEndian);
        exsWriteU32 (file, start + 8, (std::uint32_t) index, bigEndian);
        const char* magic = bigEndian ? "SOBT" : "TBOS";
        std::memcpy (file.data() + start + 16, magic, 4);
        const auto utf8 = name.toRawUTF8();
        std::memcpy (file.data() + start + 20, utf8,
                     juce::jmin ((size_t) 63, std::strlen (utf8)));
        std::copy (content.begin(), content.end(), file.begin() + (std::ptrdiff_t) start + 84);
    }
}

TEST_CASE ("EXS import parses endian variants and legacy flagged block types")
{
    std::vector<std::uint8_t> file;
    std::vector<std::uint8_t> sample (592, 0);
    exsWriteU32 (sample, 8, 48000, false);
    exsWriteU32 (sample, 12, 24, false);
    exsWriteU32 (sample, 16, 2, false);
    const char* stale = "/Volumes/Old Library/Strings/Cello C3.wav";
    const char* filename = "Cello C3.wav";
    std::memcpy (sample.data() + 80, stale, std::strlen (stale));
    std::memcpy (sample.data() + 336, filename, std::strlen (filename));
    exsAppendBlock (file, false, 0x43, 7, "Cello sample", sample);

    std::vector<std::uint8_t> group (90, 0);
    group[0] = (std::uint8_t) -2;
    group[1] = 10;
    group[5] = 20;
    group[6] = 110;
    exsWriteU32 (group, 80, 2, false);
    group[84] = 2;
    exsAppendBlock (file, false, 0x42, 3, "Round robin 3", group);

    std::vector<std::uint8_t> zone (96, 0);
    zone[0] = 1 | 4 | 8;
    zone[1] = 48;
    zone[2] = (std::uint8_t) -12;
    zone[3] = (std::uint8_t) -15;
    zone[4] = (std::uint8_t) -3;
    zone[6] = 36;
    zone[7] = 60;
    zone[9] = 12;
    zone[10] = 120;
    exsWriteU32 (zone, 12, 100, false);
    exsWriteU32 (zone, 16, 1000, false);
    exsWriteU32 (zone, 20, 200, false);
    exsWriteU32 (zone, 24, 900, false);
    exsWriteU32 (zone, 28, 25, false);
    zone[33] = 1 | 4;
    zone[34] = 2;
    zone[80] = (std::uint8_t) -1;
    exsWriteU32 (zone, 88, 3, false);
    exsWriteU32 (zone, 92, 7, false);
    exsAppendBlock (file, false, 0x41, 11, "Cello zone", zone);

    const auto parsed = parseExs (file.data(), file.size());
    REQUIRE (parsed.succeeded());
    REQUIRE (parsed.samples.size() == 1);
    REQUIRE (parsed.zones.size() == 1);
    CHECK (parsed.samples.front().id == 7);
    CHECK (parsed.samples.front().fileName == "Cello C3.wav");
    CHECK (parsed.samples.front().sampleRate == 48000);
    const auto& z = parsed.zones.front();
    CHECK (z.sampleIndex == 7);
    CHECK (z.groupIndex == 3);
    CHECK (z.mapping.keyLow == 36);
    CHECK (z.mapping.keyHigh == 60);
    CHECK (z.mapping.velocityLow == 12);
    CHECK (z.mapping.velocityHigh == 120);
    CHECK (z.mapping.rootNote == 48);
    CHECK (z.mapping.tuneSemitones == Approx (-1.12f));
    CHECK (z.oneShot);
    CHECK (z.reverse);
    CHECK (z.loop);
    CHECK (z.loopPlayToEndOnRelease);
    CHECK (z.loopDirection == 2);
    REQUIRE (parsed.groups.count (3) == 1);
    CHECK (parsed.groups.at (3).roundRobin);
    CHECK (parsed.groups.at (3).roundRobinPosition == 2);

    std::vector<std::uint8_t> bigEndianFile;
    std::vector<std::uint8_t> bigZone (96, 0);
    bigZone[1] = 64;
    bigZone[6] = 60;
    bigZone[7] = 72;
    exsWriteU32 (bigZone, 16, 4000, true);
    exsWriteU32 (bigZone, 92, 1, true);
    exsAppendBlock (bigEndianFile, true, 1, 0, "Big endian", bigZone);
    const auto bigParsed = parseExs (bigEndianFile.data(), bigEndianFile.size());
    REQUIRE (bigParsed.succeeded());
    CHECK (bigParsed.zones.front().sampleEnd == 4000);

    bigEndianFile.pop_back();
    const auto truncated = parseExs (bigEndianFile.data(), bigEndianFile.size());
    CHECK_FALSE (truncated.succeeded());
    CHECK (truncated.malformedBlocks == 1);
}

TEST_CASE ("EXS sample resolution recovers stale paths in nearby folders")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("dish-soap-exs-test", {}, true);
    const auto samples = folder.getChildFile ("Sampler Samples").getChildFile ("Strings");
    REQUIRE (samples.createDirectory().wasOk());
    const auto actual = samples.getChildFile ("Cello C3.wav");
    REQUIRE (actual.replaceWithText ("fixture"));
    const auto instrument = folder.getChildFile ("Cellos.exs");
    REQUIRE (instrument.replaceWithText ("fixture"));

    ExsSampleSpec sample;
    sample.filePath = "Z:\\Missing\\Legacy\\Cello C3.wav";
    sample.fileName = "cello c3.WAV";
    CHECK (resolveExsSampleFile (instrument, sample) == actual);
    CHECK (folder.deleteRecursively());
}

TEST_CASE ("Arpeggiator step and strum helpers stay bounded and deterministic")
{
    using namespace dsp::arp;
    CHECK (wrapIndex (5, 4) == 1);
    CHECK (wrapIndex (-1, 4) == 3);
    CHECK (transposedNote (2, -12) == 0);
    CHECK (transposedNote (124, 12) == 127);
    CHECK (scaledVelocity (100, 0.5f, 1.2f) == 60);
    CHECK (scaledVelocity (127, 1.0f, 1.5f) == 127);

    constexpr double sampleRate = 48000.0;
    constexpr double subdivision = 12000.0;
    CHECK (strumDelaySamples (0, 3, 20.0f, sampleRate, subdivision) == Approx (0.0));
    CHECK (strumDelaySamples (1, 3, 20.0f, sampleRate, subdivision) == Approx (960.0));
    CHECK (strumDelaySamples (2, 3, 20.0f, sampleRate, subdivision) == Approx (1920.0));
    CHECK (strumDelaySamples (0, 3, -20.0f, sampleRate, subdivision) == Approx (1920.0));
    CHECK (strumDelaySamples (2, 3, -20.0f, sampleRate, subdivision) == Approx (0.0));

    // An extreme requested strum is held within the subdivision budget.
    CHECK (strumDelaySamples (3, 4, 1000.0f, sampleRate, 1000.0) == Approx (800.0));
}

TEST_CASE ("Step sequencer probability and ratchet timing are deterministic")
{
    using namespace dsp::stepseq;
    CHECK_FALSE (fires (0, 0, 0, 0, 0));
    CHECK (fires (100, 0, 0, 0, 0));

    int hits = 0;
    for (int cycle = 0; cycle < 1000; ++cycle)
    {
        const bool a = fires (37, cycle, 2, 5, 11);
        const bool b = fires (37, cycle, 2, 5, 11);
        CHECK (a == b);
        hits += a ? 1 : 0;
    }
    CHECK (hits > 320);
    CHECK (hits < 420);

    CHECK (eventQuarter (4.0, 0.25, -50, 0, 4) == Approx (3.875));
    CHECK (eventQuarter (4.0, 0.25, 0, 3, 4) == Approx (4.1875));
    CHECK (eventQuarter (4.0, 0.25, 50, 7, 8) == Approx (4.34375));
}

TEST_CASE ("Beat pattern recording and polymeter timing stay bounded")
{
    using namespace dsp::beatpattern;
    CHECK (positiveModulo (0, 15) == 0);
    CHECK (positiveModulo (16, 15) == 1);
    CHECK (positiveModulo (-1, 15) == 14);

    // A hit 42% late belongs to the nearest step and preserves its feel.
    const auto loose = mapRecordedHit (4.355, 4.0, 0.25, 15, 0);
    CHECK (loose.index == 1);
    CHECK (loose.nudgePercent == 42);

    const auto half = mapRecordedHit (4.355, 4.0, 0.25, 15, 1);
    CHECK (half.index == 1);
    CHECK (half.nudgePercent == 21);

    const auto tight = mapRecordedHit (4.355, 4.0, 0.25, 15, 2);
    CHECK (tight.index == 1);
    CHECK (tight.nudgePercent == 0);

    // Nearest-step rounding wraps across a pad's independent cycle.
    const auto wrapped = mapRecordedHit (7.74, 4.0, 0.25, 15, 2);
    CHECK (wrapped.index == 0);
    CHECK (wrapped.nudgePercent == 0);
}

TEST_CASE ("Step parameter locks are independent and fall back cleanly")
{
    dsp::StepLocks locks;
    CHECK (locks.count() == 0);
    CHECK (dsp::lockedGainDb (locks, -3.0f) == Approx (-3.0f));
    CHECK (dsp::lockedPan (locks, 0.25f) == Approx (0.25f));
    CHECK (dsp::lockedCutoff (locks, 4200.0f) == Approx (4200.0f));
    CHECK (dsp::lockedResonance (locks, 0.35f) == Approx (0.35f));

    locks.gainDeciDb = -125;
    locks.panPercent = 80;
    locks.cutoffHz = 735;
    locks.resonancePercent = 62;
    locks.setEnabled (dsp::StepLockTarget::gain, true);
    locks.setEnabled (dsp::StepLockTarget::cutoff, true);
    CHECK (locks.count() == 2);
    CHECK (dsp::lockedGainDb (locks, 0.0f) == Approx (-12.5f));
    CHECK (dsp::lockedPan (locks, 0.25f) == Approx (0.25f));
    CHECK (dsp::lockedCutoff (locks, 4200.0f) == Approx (735.0f));

    locks.setEnabled (dsp::StepLockTarget::pan, true);
    locks.setEnabled (dsp::StepLockTarget::resonance, true);
    CHECK (locks.count() == 4);
    CHECK (dsp::lockedPan (locks, 0.0f) == Approx (0.8f));
    CHECK (dsp::lockedResonance (locks, 0.0f) == Approx (0.62f));

    locks.setEnabled (dsp::StepLockTarget::gain, false);
    CHECK (locks.count() == 3);
    CHECK (dsp::lockedGainDb (locks, 2.0f) == Approx (2.0f));
}

TEST_CASE ("Modulation matrix combines bipolar and unipolar routes")
{
    std::array<dsp::ModSlot, 4> slots {};
    slots[0] = { dsp::ModSource::lfo1, dsp::ModDestination::pitch, 0.5f };
    slots[1] = { dsp::ModSource::filterEnvelope, dsp::ModDestination::cutoff, -0.25f };
    slots[2] = { dsp::ModSource::velocity, dsp::ModDestination::timbre, 1.0f };
    slots[3] = { dsp::ModSource::lfo2, dsp::ModDestination::resonance, 0.4f };

    const auto frame = dsp::evaluateModMatrix (slots, -0.5f, 0.75f,
                                                0.8f, 0.3f, 0.6f);
    CHECK (frame.pitchSemitones == Approx (-3.0f));
    CHECK (frame.cutoffOctaves == Approx (-0.8f));
    CHECK (frame.timbre == Approx (0.3f));
    CHECK (frame.resonance == Approx (0.3f));
    CHECK (frame.level == Approx (0.0f));
    CHECK (dsp::activeModRoutes (slots) == 4);

    slots[0].source = dsp::ModSource::off;
    slots[1].amount = 0.0f;
    CHECK (dsp::activeModRoutes (slots) == 2);

    slots = {};
    slots[0] = { dsp::ModSource::modWheel, dsp::ModDestination::position, 1.0f };
    const auto position = dsp::evaluateModMatrix (
        slots, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.8f);
    CHECK (position.position == Approx (0.4f));
}

TEST_CASE ("Track modulation sources and destination curves are deterministic")
{
    using dsp::ModResponseCurve;

    SECTION ("response curves preserve sign and endpoints")
    {
        CHECK (dsp::applyModResponseCurve (0.5f, ModResponseCurve::linear) == Approx (0.5f));
        CHECK (dsp::applyModResponseCurve (0.5f, ModResponseCurve::easeIn) == Approx (0.25f));
        CHECK (dsp::applyModResponseCurve (-0.5f, ModResponseCurve::easeOut) == Approx (-0.75f));
        CHECK (dsp::applyModResponseCurve (0.5f, ModResponseCurve::sCurve) == Approx (0.5f));
        CHECK (dsp::applyModResponseCurve (1.0f, ModResponseCurve::sCurve) == Approx (1.0f));
    }

    SECTION ("repeating envelope attacks, holds, releases and wraps")
    {
        CHECK (dsp::repeatingEnvelopeValue (0.0, 0.2f, 0.25f, false) == Approx (0.0f));
        CHECK (dsp::repeatingEnvelopeValue (0.1, 0.2f, 0.25f, false) == Approx (0.5f));
        CHECK (dsp::repeatingEnvelopeValue (0.5, 0.2f, 0.25f, false) == Approx (1.0f));
        CHECK (dsp::repeatingEnvelopeValue (0.875, 0.2f, 0.25f, false) == Approx (0.5f));
        CHECK (dsp::repeatingEnvelopeValue (1.1, 0.2f, 0.25f, true) == Approx (0.0f));
    }

    SECTION ("step source wraps both forwards and backwards")
    {
        const std::array<float, 8> steps { 0.0f, 0.1f, 0.2f, 0.3f,
                                           0.4f, 0.5f, 0.6f, 1.0f };
        CHECK (dsp::stepModulatorValue (0.0, steps, false) == Approx (0.0f));
        CHECK (dsp::stepModulatorValue (7.9, steps, false) == Approx (1.0f));
        CHECK (dsp::stepModulatorValue (8.0, steps, false) == Approx (0.0f));
        CHECK (dsp::stepModulatorValue (-1.0, steps, false) == Approx (1.0f));
        CHECK (dsp::stepModulatorValue (1.0, steps, true) == Approx (-0.8f));
    }

    SECTION ("block follower uses attack and release independently")
    {
        const float rising = dsp::followEnvelopeBlock (0.0f, 1.0f, 1000.0, 100, 100.0f, 1000.0f);
        CHECK (rising == Approx (1.0f - std::exp (-1.0f)).epsilon (0.0001));
        const float falling = dsp::followEnvelopeBlock (rising, 0.0f, 1000.0, 100, 100.0f, 1000.0f);
        CHECK (falling == Approx (rising * std::exp (-0.1f)).epsilon (0.0001));
    }

    CHECK (dsp::trackModSourceFromString ("follower") == dsp::TrackModSource::follower);
    CHECK (dsp::trackModSourceFromString ("unknown") == dsp::TrackModSource::lfo);
    CHECK (dsp::modResponseCurveFromString ("easeOut") == ModResponseCurve::easeOut);
}

TEST_CASE ("User wavetable import normalizes cycles and builds mip levels")
{
    constexpr int cycleLength = 256;
    juce::AudioBuffer<float> single (1, cycleLength);
    for (int sample = 0; sample < cycleLength; ++sample)
        single.setSample (0, sample, 0.2f + 0.7f * std::sin (
            juce::MathConstants<float>::twoPi * (float) sample / cycleLength));

    auto one = dsp::importWavetable (single, "Single", dsp::WavetableImportMode::autoDetect);
    REQUIRE (one != nullptr);
    CHECK (one->valid());
    CHECK (one->sourceFrameCount == 1);
    CHECK ((int) one->table.mips.size() == dsp::Wavetable::numMips);
    for (int sample = 0; sample < dsp::Wavetable::frameLen; sample += 97)
        CHECK (one->table.frame (0, 0)[sample]
               == Approx (one->table.frame (0, 7)[sample]).margin (1.0e-4));

    juce::AudioBuffer<float> strip (1, cycleLength * dsp::Wavetable::numFrames);
    for (int frame = 0; frame < dsp::Wavetable::numFrames; ++frame)
        for (int sample = 0; sample < cycleLength; ++sample)
        {
            const float phase = juce::MathConstants<float>::twoPi
                              * (float) sample / cycleLength;
            const float sine = std::sin (phase);
            const float square = sine >= 0.0f ? 1.0f : -1.0f;
            const float blend = (float) frame / (dsp::Wavetable::numFrames - 1);
            strip.setSample (0, frame * cycleLength + sample,
                             sine + (square - sine) * blend);
        }

    auto many = dsp::importWavetable (strip, "Strip", dsp::WavetableImportMode::frameStrip);
    REQUIRE (many != nullptr);
    CHECK (many->sourceFrameCount == dsp::Wavetable::numFrames);
    CHECK (many->sourceFrameLength == cycleLength);
    float difference = 0.0f;
    for (int sample = 0; sample < dsp::Wavetable::frameLen; ++sample)
        difference += std::abs (many->table.frame (0, 0)[sample]
                              - many->table.frame (0, 7)[sample]);
    CHECK (difference > 50.0f);
}

TEST_CASE ("Dynamic EQ gain is bounded, bipolar, and smooth at threshold")
{
    CHECK (dsp::dynamicEqGainDb (-40.0f, -24.0f, -8.0f) == Approx (0.0f));
    CHECK (dsp::dynamicEqGainDb (-24.0f, -24.0f, -8.0f) == Approx (0.0f));
    CHECK (dsp::dynamicEqGainDb (-18.0f, -24.0f, -8.0f) == Approx (-4.0f));
    CHECK (dsp::dynamicEqGainDb (-12.0f, -24.0f, -8.0f) == Approx (-8.0f));
    CHECK (dsp::dynamicEqGainDb (0.0f, -24.0f, -8.0f) == Approx (-8.0f));
    CHECK (dsp::dynamicEqGainDb (-18.0f, -24.0f, 6.0f) == Approx (3.0f));
    CHECK (dsp::dynamicEqGainDb (0.0f, -24.0f, 0.0f) == Approx (0.0f));

    const float justBelow = dsp::dynamicEqGainDb (-24.001f, -24.0f, -12.0f);
    const float justAbove = dsp::dynamicEqGainDb (-23.999f, -24.0f, -12.0f);
    CHECK (std::abs (justAbove - justBelow) < 1.0e-4f);

    auto detectorRms = [] (float toneHz)
    {
        constexpr double sampleRate = 48000.0;
        dsp::Biquad detector;
        detector.makeBandpass (sampleRate, 1000.0f, 4.0f);
        double sum = 0.0;
        constexpr int samples = 48000;
        for (int sample = 0; sample < samples; ++sample)
        {
            const float input = std::sin (juce::MathConstants<float>::twoPi
                * toneHz * (float) sample / (float) sampleRate);
            const float output = detector.process (input);
            if (sample >= 2048) sum += (double) output * output;
        }
        return std::sqrt (sum / (samples - 2048));
    };
    CHECK (detectorRms (1000.0f) > detectorRms (200.0f) * 10.0);
}

namespace
{
    // Runs the glitch engine over `steps` steps of a test signal and keeps
    // what went in and what came out. The signal never repeats within the
    // run, so a sample can be recognised wherever the engine plays it back.
    struct GlitchRun
    {
        std::vector<float> in, out;
        std::vector<uint32_t> active;
        int step = 0;
        float input (int sample) const { return in[(size_t) sample]; }
        float output (int sample) const { return out[(size_t) sample]; }
    };

    float glitchTestSignal (int n)
    {
        return 0.35f * std::sin ((float) n * 0.013f) + 0.25f * std::sin ((float) n * 0.00071f + 1.0f)
             + 0.1f * ((float) (n % 4099) / 4099.0f - 0.5f);
    }

    GlitchRun runGlitch (const dsp::GlitchSettings& settings, int steps, int stepSamples = 6000,
                         double rate = 48000.0, uint32_t heldFromStep4 = 0)
    {
        dsp::GlitchEngine engine;
        engine.prepare (rate);
        GlitchRun run;
        run.step = stepSamples;
        auto s = settings;
        for (int n = 0; n < steps * stepSamples; ++n)
        {
            const int tick = n / stepSamples;
            s.held = tick == 4 ? heldFromStep4 : 0u;
            const float x = glitchTestSignal (n);
            const auto frame = engine.process (x, -x, s, tick, (double) stepSamples,
                                               (double) (n % stepSamples) / (double) stepSamples);
            run.in.push_back (x);
            run.out.push_back (frame.left);
            run.active.push_back (frame.active);
            REQUIRE (std::isfinite (frame.left));
            REQUIRE (std::isfinite (frame.right));
            REQUIRE (std::abs (frame.left) <= 4.0f);
            if ((frame.active & dsp::glitch::bit (dsp::glitch::gate)) == 0)
                REQUIRE (frame.right == Approx (-frame.left).margin (1.0e-5));
        }
        return run;
    }

    dsp::GlitchSettings glitchWithStep (int lane, int step, int count = 1)
    {
        dsp::GlitchSettings s;
        for (int i = 0; i < count; ++i)
            s.steps[(size_t) lane] = (uint16_t) (s.steps[(size_t) lane] | (1u << (unsigned) (step + i)));
        return s;
    }
}

TEST_CASE ("Glitch engine: an empty pattern passes the sound through untouched", "[glitch]")
{
    const auto run = runGlitch (dsp::GlitchSettings(), 6);
    for (size_t n = 0; n < run.in.size(); ++n)
    {
        REQUIRE (run.out[n] == run.in[n]);
        REQUIRE (run.active[n] == 0u);
    }
}

TEST_CASE ("Glitch engine: every effect changes its step and hands back the live sound after it", "[glitch]")
{
    for (int lane = 0; lane < dsp::glitch::numLanes; ++lane)
    {
        INFO ("lane " << lane);
        const auto run = runGlitch (glitchWithStep (lane, 4), 8);
        const int L = run.step;

        // Untouched before the step, exactly.
        for (int n = 0; n < 4 * L; ++n)
            REQUIRE (run.output (n) == run.input (n));

        double changed = 0.0;
        for (int n = 4 * L; n < 5 * L; ++n)
        {
            changed += std::abs (run.output (n) - run.input (n));
            REQUIRE ((run.active[(size_t) n] & dsp::glitch::bit (lane)) != 0u);
        }
        CHECK (changed / (double) L > 0.002);

        // A few milliseconds after it ends the live sound is back, exactly.
        for (int n = 5 * L + 400; n < 8 * L; ++n)
        {
            REQUIRE (run.output (n) == run.input (n));
            REQUIRE (run.active[(size_t) n] == 0u);
        }
    }
}

TEST_CASE ("Glitch engine: stutter repeats the sound at the step, starting with the live pass", "[glitch]")
{
    auto s = glitchWithStep (dsp::glitch::stutter, 4);
    s.stutterRepeats = 4;
    s.stutterSlide = 0.0f;
    s.stutterFade = 0.0f;
    const auto run = runGlitch (s, 6);
    const int L = run.step, slice = L / 4, start = 4 * L;

    // The first pass is what is playing.
    for (int i = 0; i < slice; ++i)
        REQUIRE (run.output (start + i) == Approx (run.input (start + i)).margin (1.0e-6));
    // Each later pass is that same slice again (away from the short joins).
    for (int repeat = 1; repeat < 4; ++repeat)
        for (int i = 120; i < slice - 8; ++i)
            REQUIRE (run.output (start + repeat * slice + i) == Approx (run.input (start + i)).margin (1.0e-5));

    SECTION ("fade makes the last repeat quieter")
    {
        s.stutterFade = 1.0f;
        const auto faded = runGlitch (s, 6);
        double last = 0.0;
        for (int i = 200; i < slice - 8; ++i)
            last = std::max (last, (double) std::abs (faded.output (start + 3 * slice + i)));
        CHECK (last < 1.0e-4);
    }

    SECTION ("neighbouring steps are one event: the same slice keeps repeating")
    {
        auto tied = glitchWithStep (dsp::glitch::stutter, 4, 2);
        tied.stutterRepeats = 4;
        tied.stutterFade = 0.0f;
        const auto longer = runGlitch (tied, 8);
        for (int repeat = 4; repeat < 8; ++repeat)
            for (int i = 120; i < slice - 8; ++i)
                REQUIRE (longer.output (start + repeat * slice + i)
                         == Approx (longer.input (start + i)).margin (1.0e-5));
    }
}

TEST_CASE ("Glitch engine: reverse plays the step before, backwards", "[glitch]")
{
    auto s = glitchWithStep (dsp::glitch::reverse, 4);
    s.reverseSteps = 1.0f;
    s.reverseFade = 0.0f;
    const auto run = runGlitch (s, 6);
    const int L = run.step, start = 4 * L;
    for (int i = 120; i < L - 8; ++i)
        REQUIRE (run.output (start + i) == Approx (run.input (start - 1 - i)).margin (1.0e-5));
}

TEST_CASE ("Glitch engine: gate, tape stop and crush do what their controls say", "[glitch]")
{
    SECTION ("gate is silent in the closed part of each chop")
    {
        auto s = glitchWithStep (dsp::glitch::gate, 4);
        s.gateChops = 4;
        s.gateWidth = 0.5f;
        s.gateSoft = 0.0f;
        const auto run = runGlitch (s, 6);
        const int L = run.step, chop = L / 4;
        for (int c = 0; c < 4; ++c)
        {
            for (int i = 200; i < chop / 2 - 8; ++i)      // open half
                REQUIRE (run.output (4 * L + c * chop + i) == Approx (run.input (4 * L + c * chop + i)).margin (2.0e-3));
            for (int i = chop / 2 + 200; i < chop - 8; ++i)   // closed half
                REQUIRE (std::abs (run.output (4 * L + c * chop + i)) < 2.0e-3f);
        }
    }

    SECTION ("tape stop ends in silence, and two tied steps stop over both")
    {
        const auto one = runGlitch (glitchWithStep (dsp::glitch::tapeStop, 4), 7);
        const int L = one.step;
        for (int n = 5 * L - 60; n < 5 * L - 8; ++n)
            REQUIRE (std::abs (one.output (n)) < 1.0e-3f);

        const auto two = runGlitch (glitchWithStep (dsp::glitch::tapeStop, 4, 2), 8);
        double middle = 0.0;
        for (int n = 5 * L - 600; n < 5 * L; ++n)     // halfway through a two-step stop: still playing
            middle = std::max (middle, (double) std::abs (two.output (n)));
        CHECK (middle > 0.02);
        for (int n = 6 * L - 60; n < 6 * L - 8; ++n)
            REQUIRE (std::abs (two.output (n)) < 1.0e-3f);
    }

    SECTION ("crush leaves only the levels its bit depth allows")
    {
        auto s = glitchWithStep (dsp::glitch::crush, 4);
        s.crushBits = 3.0f;
        s.crushRate = 0.0f;
        const auto run = runGlitch (s, 6);
        const int L = run.step;
        for (int n = 4 * L + 400; n < 5 * L - 8; ++n)
        {
            const float levels = run.output (n) * 4.0f;       // 3 bits: steps of a quarter
            REQUIRE (levels == Approx (std::round (levels)).margin (1.0e-4));
        }
    }
}

TEST_CASE ("Glitch engine: effects stack on one step", "[glitch]")
{
    // Stutter with crush: the repeats are there and so are the coarse levels.
    auto s = glitchWithStep (dsp::glitch::stutter, 4);
    s.steps[dsp::glitch::crush] = s.steps[dsp::glitch::stutter];
    s.stutterRepeats = 2;
    s.stutterFade = 0.0f;
    s.crushBits = 3.0f;
    s.crushRate = 0.0f;
    const auto run = runGlitch (s, 6);
    const int L = run.step, slice = L / 2, start = 4 * L;
    for (int i = 400; i < slice - 8; ++i)
    {
        const float expected = std::round (run.input (start + i) * 4.0f) / 4.0f;
        REQUIRE (run.output (start + slice + i) == Approx (expected).margin (1.0e-4));
        const uint32_t both = dsp::glitch::bit (dsp::glitch::stutter) | dsp::glitch::bit (dsp::glitch::crush);
        REQUIRE ((run.active[(size_t) (start + i)] & both) == both);
    }
}

TEST_CASE ("Glitch engine: the same place in the song always gets the same edits", "[glitch]")
{
    // Chance, the random roll and chaos are all decided from the step number.
    dsp::GlitchSettings s;
    s.random = true;
    s.amount = 0.8f;
    const auto first = runGlitch (s, 40, 1200);
    const auto again = runGlitch (s, 40, 1200);
    REQUIRE (first.out == again.out);

    int busy = 0;
    for (int step = 0; step < 40; ++step)
        if (first.active[(size_t) (step * 1200 + 600)] != 0u) ++busy;
    CHECK (busy > 8);       // a high amount glitches often...
    CHECK (busy < 40);      // ...but not every step

    s.amount = 0.0f;
    const auto silent = runGlitch (s, 12, 1200);
    for (size_t n = 0; n < silent.in.size(); ++n)
        REQUIRE (silent.out[n] == silent.in[n]);

    // Chance 0 on a lane keeps its pattern steps from ever playing; 100% always plays them.
    auto pattern = glitchWithStep (dsp::glitch::reverse, 4);
    CHECK (dsp::GlitchEngine::lanesAt (pattern, 4) == dsp::glitch::bit (dsp::glitch::reverse));
    CHECK (dsp::GlitchEngine::lanesAt (pattern, 20) == dsp::glitch::bit (dsp::glitch::reverse));
    CHECK (dsp::GlitchEngine::lanesAt (pattern, 5) == 0u);
    pattern.chance[dsp::glitch::reverse] = 0.0f;
    CHECK (dsp::GlitchEngine::lanesAt (pattern, 4) == 0u);

    // A shorter pattern loops sooner.
    auto shorter = glitchWithStep (dsp::glitch::gate, 1);
    shorter.length = 3;
    CHECK (dsp::GlitchEngine::lanesAt (shorter, 1) != 0u);
    CHECK (dsp::GlitchEngine::lanesAt (shorter, 4) != 0u);
    CHECK (dsp::GlitchEngine::lanesAt (shorter, 5) == 0u);

    // A chaos step turns on at least one other effect.
    const auto chaos = glitchWithStep (dsp::glitch::chaos, 2);
    const auto lanes = dsp::GlitchEngine::lanesAt (chaos, 2);
    CHECK ((lanes & dsp::glitch::bit (dsp::glitch::chaos)) != 0u);
    CHECK ((lanes & ~dsp::glitch::bit (dsp::glitch::chaos)) != 0u);
}

TEST_CASE ("Glitch engine: an effect held by hand starts at once and stops when let go", "[glitch]")
{
    const auto run = runGlitch (dsp::GlitchSettings(), 8, 6000, 48000.0, dsp::glitch::bit (dsp::glitch::gate));
    const int L = run.step;
    for (int n = 0; n < 4 * L; ++n)
        REQUIRE (run.active[(size_t) n] == 0u);
    for (int n = 4 * L; n < 5 * L; ++n)
        REQUIRE (run.active[(size_t) n] == dsp::glitch::bit (dsp::glitch::gate));
    for (int n = 5 * L + 400; n < 8 * L; ++n)
        REQUIRE (run.output (n) == run.input (n));
}

TEST_CASE ("Glitch engine: one sound is joined to the next with a short crossfade, not a click", "[glitch]")
{
    // A slow, smooth tone: its own sample-to-sample change is tiny, so a hard
    // cut to another part of it would stand out as a jump many times larger.
    constexpr int L = 6000;
    const auto tone = [] (int n) { return 0.5f * std::sin ((float) n * 0.0131f); };
    const float natural = 0.5f * 0.0131f;

    for (const int lane : { dsp::glitch::stutter, dsp::glitch::reverse, dsp::glitch::scatter,
                            dsp::glitch::tapeStop, dsp::glitch::repitch, dsp::glitch::filter,
                            dsp::glitch::freeze, dsp::glitch::shuffle, dsp::glitch::gate })
    {
        INFO ("lane " << lane);
        auto s = glitchWithStep (lane, 4, 2);
        s.steps[(size_t) lane] = (uint16_t) (s.steps[(size_t) lane] | (1u << 9));
        s.stutterRepeats = 16;
        s.scatterSlices = 8;
        s.shuffleSlices = 8;
        s.reverseFade = 0.0f;
        s.freezeMs = 8.0f;
        dsp::GlitchEngine engine;
        engine.prepare (48000.0);
        float previous = 0.0f, worst = 0.0f;
        for (int n = 0; n < 14 * L; ++n)
        {
            const float x = tone (n);
            const auto frame = engine.process (x, x, s, n / L, (double) L, (double) (n % L) / (double) L);
            if (n > 0) worst = std::max (worst, std::abs (frame.left - previous));
            previous = frame.left;
        }
        // A hard cut could jump by up to 1.0. Repitch plays an octave up, so
        // its own change per sample is twice the tone's.
        CHECK (worst < 0.05f);
        CHECK (worst >= natural * 0.9f);
    }
}

TEST_CASE ("Glitch engine: every effect at once, at the extremes, stays finite at any rate", "[glitch]")
{
    for (const double rate : { 22050.0, 44100.0, 192000.0 })
    {
        dsp::GlitchSettings s;
        for (auto& steps : s.steps) steps = 0xffff;
        s.stutterRepeats = 16; s.stutterSlide = 1.0f; s.stutterFade = 1.0f;
        s.reverseSteps = 4.0f; s.reverseFade = 1.0f;
        s.scatterReach = 1.0f; s.scatterSlices = 8; s.scatterBackwards = 1.0f;
        s.tapeTime = 0.1f; s.tapeSpin = 1.0f;
        s.gateChops = 16; s.gateWidth = 0.1f; s.gateSoft = 1.0f;
        s.chaosWild = 1.0f;
        s.pitchSemitones = 24.0f; s.pitchGlide = 1.0f;
        s.crushBits = 2.0f; s.crushRate = 1.0f;
        s.filterDirection = 1.0f; s.filterReso = 1.0f;
        s.freezeMs = 5.0f; s.freezeDrift = 1.0f;
        s.shuffleSlices = 8; s.shuffleOrder = 8;
        runGlitch (s, 24, (int) (rate * 0.03), rate);     // very short steps

        // One lane at a time with the same extremes, and long steps.
        for (int lane = 0; lane < dsp::glitch::numLanes; ++lane)
        {
            auto single = s;
            for (auto& steps : single.steps) steps = 0;
            single.steps[(size_t) lane] = 0x0ff0;
            runGlitch (single, 18, (int) (rate * 0.2), rate);
        }
    }

    // Shuffle never plays the slices in their original order.
    for (int slices : { 2, 3, 4, 6, 8 })
        for (int order = 1; order <= 8; ++order)
        {
            bool moved = false;
            std::vector<bool> seen ((size_t) slices, false);
            for (int position = 0; position < slices; ++position)
            {
                const int from = dsp::GlitchEngine::shuffledSlice (slices, order, position);
                REQUIRE (from >= 0);
                REQUIRE (from < slices);
                seen[(size_t) from] = true;
                moved = moved || from != position;
            }
            CHECK (moved);
            for (const bool used : seen) CHECK (used);
        }
}

TEST_CASE ("Radio simulator models bandwidth, mono receivers and squelch")
{
    constexpr double rate = 48000.0;

    SECTION ("custom clean channel is effectively unity")
    {
        dsp::RadioSimulator radio;
        radio.prepare (rate);
        dsp::RadioParams p;
        p.model = dsp::RadioModel::custom;
        p.lowCutHz = 20.0f; p.highCutHz = 20000.0f;
        p.drive = 0.0f; p.compression = 0.0f;
        p.noise = 0.0f; p.staticAmount = 0.0f;
        p.hum = 0.0f; p.flutter = 0.0f;
        p.tuning = 0.0f; p.distance = 0.0f; p.squelch = 0.0f;
        double inputEnergy = 0.0, outputEnergy = 0.0;
        for (int i = 0; i < 12000; ++i)
        {
            const float x = std::sin ((float) i * 2.0f * 3.14159265358979f
                                      * 1000.0f / (float) rate) * 0.2f;
            const auto frame = radio.process (x, -x, p);
            if (i > 2000)
            {
                inputEnergy += (double) x * x;
                outputEnergy += (double) frame.left * frame.left;
            }
        }
        CHECK (std::sqrt (outputEnergy / inputEnergy) == Approx (1.0).margin (0.02));
    }

    SECTION ("walkie-talkie rejects treble more strongly than FM")
    {
        dsp::RadioSimulator fm, walkie;
        fm.prepare (rate); walkie.prepare (rate);
        dsp::RadioParams fp;
        fp.model = dsp::RadioModel::fm;
        fp.lowCutHz = 60.0f; fp.highCutHz = 15000.0f;
        dsp::RadioParams wp;
        wp.model = dsp::RadioModel::walkieTalkie;
        wp.lowCutHz = 380.0f; wp.highCutHz = 2900.0f;

        double fmI = 0.0, fmQ = 0.0, walkieI = 0.0, walkieQ = 0.0;
        for (int i = 0; i < 24000; ++i)
        {
            const float phase = (float) i * 2.0f * 3.14159265358979f
                                * 8000.0f / (float) rate;
            const float x = std::sin (phase) * 0.25f;
            const auto a = fm.process (x, x, fp);
            const auto b = walkie.process (x, x, wp);
            if (i > 2000)
            {
                // Correlate against the stimulus rather than comparing total
                // energy: each receiver intentionally has a different noise
                // floor, which should not masquerade as passed 8 kHz program.
                fmI += (double) a.left * std::sin (phase);
                fmQ += (double) a.left * std::cos (phase);
                walkieI += (double) b.left * std::sin (phase);
                walkieQ += (double) b.left * std::cos (phase);
            }
        }
        const double fmTone = std::hypot (fmI, fmQ);
        const double walkieTone = std::hypot (walkieI, walkieQ);
        CHECK (walkieTone < fmTone * 0.25);
    }

    SECTION ("voice-radio models collapse program audio to mono")
    {
        dsp::RadioSimulator radio;
        radio.prepare (rate);
        dsp::RadioParams p;
        p.model = dsp::RadioModel::intercom;
        p.lowCutHz = 300.0f; p.highCutHz = 4000.0f;
        p.noise = 0.0f; p.staticAmount = 0.0f; p.distance = 0.0f;
        double difference = 0.0, signal = 0.0;
        for (int i = 0; i < 8000; ++i)
        {
            const float left = std::sin ((float) i * 0.09f) * 0.4f;
            const auto frame = radio.process (left, 0.0f, p);
            difference += std::abs (frame.left - frame.right);
            signal += std::abs (frame.left) + std::abs (frame.right);
        }
        // Independent analogue noise remains, but the actual program is mono.
        CHECK (difference < signal * 0.20);
    }

    SECTION ("squelch closes on an absent carrier")
    {
        dsp::RadioSimulator radio;
        radio.prepare (rate);
        dsp::RadioParams p;
        p.model = dsp::RadioModel::custom;
        p.squelch = 1.0f;
        dsp::RadioFrame last;
        for (int i = 0; i < 5000; ++i)
            last = radio.process (0.0f, 0.0f, p);
        CHECK (last.squelched);
        CHECK (last.left == Approx (0.0f).margin (1.0e-6f));
        CHECK (last.right == Approx (0.0f).margin (1.0e-6f));
    }

    SECTION ("every model falls silent after its input does")
    {
        // A noisy setting (the "Distant Signal" preset's knobs, plus hum):
        // the receiver's noise rides on the programme and fades out after it.
        for (int model = 0; model <= 6; ++model)
        {
            INFO ("model " << model);
            dsp::RadioSimulator radio;
            radio.prepare (rate);
            dsp::RadioParams p;
            p.model = static_cast<dsp::RadioModel> (model);
            p.lowCutHz = 120.0f; p.highCutHz = 9000.0f;
            p.noise = 0.24f; p.staticAmount = 0.26f; p.hum = 0.1f;
            p.flutter = 0.42f; p.tuning = 0.18f; p.distance = 0.78f;

            double noisyWhilePlaying = 0.0;
            for (int i = 0; i < (int) rate; ++i)
            {
                const float x = 0.2f * std::sin ((float) i * 2.0f * 3.14159265358979f
                                                 * 440.0f / (float) rate);
                const auto frame = radio.process (x, x, p);
                noisyWhilePlaying = std::max (noisyWhilePlaying, (double) std::abs (frame.left));
            }
            CHECK (noisyWhilePlaying > 0.01);

            float tailPeak = 0.0f;
            for (int i = 0; i < 2 * (int) rate; ++i)
            {
                const auto frame = radio.process (0.0f, 0.0f, p);
                if (i > (int) rate)
                    tailPeak = std::max ({ tailPeak, std::abs (frame.left), std::abs (frame.right) });
            }
            CHECK (tailPeak < 1.0e-5f);
        }
    }

    SECTION ("Noise and Static at zero add no hiss under a held input")
    {
        // A small DC input keeps the receiver "on" while its low cut removes
        // the input itself, so whatever comes out is noise the radio added.
        auto residual = [&] (dsp::RadioModel model, float noise, float staticAmount)
        {
            dsp::RadioSimulator radio;
            radio.prepare (rate);
            dsp::RadioParams p;
            p.model = model;
            p.lowCutHz = 100.0f; p.highCutHz = 5200.0f;
            p.compression = 0.0f; p.drive = 0.0f;
            p.noise = noise; p.staticAmount = staticAmount;
            p.hum = 0.0f; p.flutter = 0.0f; p.tuning = 0.0f; p.distance = 0.0f;
            double energy = 0.0;
            for (int i = 0; i < (int) rate; ++i)
            {
                const auto frame = radio.process (0.01f, 0.01f, p);
                if (i > (int) rate / 2)
                    energy += (double) frame.left * frame.left;
            }
            return std::sqrt (energy / (rate / 2));
        };
        for (auto model : { dsp::RadioModel::am, dsp::RadioModel::fm, dsp::RadioModel::cb,
                            dsp::RadioModel::walkieTalkie, dsp::RadioModel::shortwave,
                            dsp::RadioModel::intercom })
        {
            INFO ("model " << (int) model);
            CHECK (residual (model, 0.0f, 0.0f) < 1.0e-5);
            CHECK (residual (model, 0.08f, 0.0f) > 1.0e-3);   // the knob still adds hiss
        }
    }

    SECTION ("High Cut limits the hiss as well as the programme")
    {
        dsp::RadioSimulator radio;
        radio.prepare (rate);
        dsp::RadioParams p;
        p.model = dsp::RadioModel::am;
        p.lowCutHz = 100.0f; p.highCutHz = 3000.0f;
        p.noise = 0.3f; p.staticAmount = 0.0f; p.hum = 0.0f;
        p.flutter = 0.0f; p.tuning = 0.0f; p.distance = 0.0f;
        dsp::Biquad above10k;
        above10k.makeHighpass (rate, 10000.0f, 0.707f);
        double total = 0.0, treble = 0.0;
        for (int i = 0; i < (int) rate; ++i)
        {
            const auto frame = radio.process (0.01f, 0.01f, p);
            const float high = above10k.process (frame.left);
            if (i > 4800)
            {
                total += (double) frame.left * frame.left;
                treble += (double) high * high;
            }
        }
        REQUIRE (total > 0.0);
        CHECK (treble / total < 0.05);   // white hiss after the filter would be about 0.5
    }
}

TEST_CASE ("Waveshaper curves are bounded and shaped as expected")
{
    using dsp::shape;
    using dsp::ShaperType;

    SECTION ("soft (tanh): bounded, monotonic, odd, gentler than hard clip")
    {
        CHECK (shape (0.5f, ShaperType::soft) == Approx (std::tanh (0.5f)));
        CHECK (shape (10.0f, ShaperType::soft) <= 1.0f);                  // bounded
        // At a moderate drive the soft curve rounds the signal off well below
        // unity, where a hard clip would already be slamming into the rail.
        CHECK (shape (2.0f, ShaperType::soft) < 0.99f);
        CHECK (shape (2.0f, ShaperType::hard) == Approx (1.0f));
        CHECK (shape (0.1f, ShaperType::soft) < shape (0.2f, ShaperType::soft));
        CHECK (shape (-0.3f, ShaperType::soft) == Approx (-shape (0.3f, ShaperType::soft)));
    }

    SECTION ("hard: clamps to [-1, 1]")
    {
        CHECK (shape (10.0f, ShaperType::hard) == Approx (1.0f));
        CHECK (shape (-10.0f, ShaperType::hard) == Approx (-1.0f));
        CHECK (shape (0.4f, ShaperType::hard) == Approx (0.4f));
    }

    SECTION ("fold stays within range even when driven hard")
    {
        for (float x = -8.0f; x <= 8.0f; x += 0.37f)
        {
            const float y = shape (x, ShaperType::fold);
            CHECK (y <= 1.0001f);
            CHECK (y >= -1.0001f);
        }
    }
}

TEST_CASE ("Antiderivative tanh preserves low-frequency tone and suppresses Nyquist foldback")
{
    dsp::AntialiasedTanh saturation;
    constexpr float gain = 6.0f;

    float lowError = 0.0f;
    for (int n = 0; n < 4800; ++n)
    {
        const float input = 0.8f * std::sin (
            juce::MathConstants<float>::twoPi * 100.0f * (float) n / 48000.0f);
        const float antialiased = saturation.process (input, gain);
        if (n > 32) lowError += std::abs (antialiased - std::tanh (input * gain));
    }
    CHECK (lowError / 4767.0f < 0.01f);

    saturation.reset();
    float naiveEnergy = 0.0f, antialiasedEnergy = 0.0f;
    for (int n = 0; n < 512; ++n)
    {
        const float input = (n & 1) == 0 ? 0.9f : -0.9f;
        const float naive = std::tanh (input * gain);
        const float antialiased = saturation.process (input, gain);
        if (n > 4)
        {
            naiveEnergy += naive * naive;
            antialiasedEnergy += antialiased * antialiased;
        }
        CHECK (std::isfinite (antialiased));
    }
    CHECK (antialiasedEnergy < naiveEnergy * 0.01f);
}

TEST_CASE ("Antiderivative tanh stays accurate for very quiet signals")
{
    // A quiet signal must come through as quiet as it went in: rounding in
    // the antiderivative once added noise near -64 dBFS, which a feedback
    // delay kept circulating for ever.
    // (First-order ADAA averages over each step, so compare with the midpoint
    // of the step: at this level tanh is linear and that is exact.)
    dsp::AntialiasedTanh saturation;
    float worst = 0.0f, previous = 0.0f;
    for (int n = 0; n < 48000; ++n)
    {
        const float input = 1.0e-4f * std::sin (
            juce::MathConstants<float>::twoPi * 220.0f * (float) n / 48000.0f);
        const float output = saturation.process (input, 1.75f, 1.0f / 1.75f);
        if (n > 32) worst = juce::jmax (worst, std::abs (output - 0.5f * (input + previous)));
        previous = input;
    }
    CHECK (worst < 1.0e-8f);   // -160 dBFS

    // Silence in, silence out.
    saturation.reset();
    for (int n = 0; n < 1000; ++n)
        CHECK (saturation.process (0.0f, 4.0f, 0.25f) == 0.0f);
}

TEST_CASE ("BitCrusher quantises amplitude and reduces sample rate")
{
    SECTION ("bit depth: 1 bit snaps to half-integer levels")
    {
        dsp::BitCrusher c;
        c.bits = 1.0f; c.downsample = 1.0f; c.reset();
        CHECK (c.process (0.3f) == Approx (0.5f));    // round(0.6)/2
        CHECK (c.process (0.1f) == Approx (0.0f));    // round(0.2)/2
    }

    SECTION ("downsample: holds each value for N input samples")
    {
        dsp::BitCrusher c;
        c.bits = 16.0f; c.downsample = 4.0f; c.reset();
        std::vector<float> out;
        for (int i = 0; i < 8; ++i)
            out.push_back (c.process ((float) i * 0.1f));

        CHECK (out[1] == Approx (out[0]));   // held
        CHECK (out[2] == Approx (out[0]));
        CHECK (out[3] == Approx (out[0]));
        CHECK (out[4] != Approx (out[0]));   // new sample latched
    }
}

TEST_CASE ("Compressor gain computer reduces above threshold only")
{
    using dsp::compressorGainDb;

    SECTION ("below threshold: no change")
    {
        CHECK (compressorGainDb (-30.0f, -20.0f, 4.0f) == Approx (0.0f));
    }
    SECTION ("above threshold: hard-knee reduction follows the ratio")
    {
        // 10 dB over threshold at 4:1 → output 10/4 = 2.5 dB over → −7.5 dB.
        CHECK (compressorGainDb (-10.0f, -20.0f, 4.0f) == Approx (-7.5f));
    }
    SECTION ("∞:1 (ratio 20 here) flattens almost everything above threshold")
    {
        CHECK (compressorGainDb (0.0f, -20.0f, 20.0f) == Approx (20.0f * (1.0f / 20.0f - 1.0f)));
    }
    SECTION ("soft knee eases in around the threshold")
    {
        // Exactly at threshold with a 12 dB knee → halfway into the knee →
        // a small but non-zero reduction (less than the hard-knee 0).
        const float soft = compressorGainDb (-20.0f, -20.0f, 4.0f, 12.0f);
        CHECK (soft < 0.0f);     // already reducing at the threshold…
        CHECK (soft > -3.0f);    // …but far gentler than the full-slope amount
    }
}

TEST_CASE ("Expander/gate gain computer attenuates below threshold only")
{
    using dsp::expanderGainDb;

    SECTION ("above threshold: signal passes untouched")
    {
        CHECK (expanderGainDb (-10.0f, -20.0f, 4.0f) == Approx (0.0f));
    }
    SECTION ("below threshold: reduction follows (ratio-1)·over")
    {
        // 10 dB under threshold at ratio 4 → (4-1)·(-10) = -30 dB.
        CHECK (expanderGainDb (-30.0f, -20.0f, 4.0f) == Approx (-30.0f));
    }
    SECTION ("range floors the maximum attenuation")
    {
        // Way below threshold would compute a huge reduction; clamp to -40.
        CHECK (expanderGainDb (-100.0f, -20.0f, 10.0f, -40.0f) == Approx (-40.0f));
    }
    SECTION ("soft knee starts the reduction before the threshold")
    {
        const float soft = expanderGainDb (-20.0f, -20.0f, 4.0f, -80.0f, 12.0f);
        CHECK (soft < 0.0f);      // already closing at the threshold…
        CHECK (soft > -8.0f);     // …but gentler than the full slope below it
    }
}

TEST_CASE ("EnvelopeFollower rises on attack and falls on release")
{
    dsp::EnvelopeFollower env;
    env.prepare (48000.0);
    env.setTimes (1.0f, 100.0f);   // 1 ms attack, 100 ms release

    // Feed full level for 5 ms → envelope should be well up.
    for (int i = 0; i < (int) (0.005 * 48000); ++i) env.process (1.0f);
    const float peak = env.getEnvelope();
    CHECK (peak > 0.9f);

    // Then silence for 5 ms → it falls, but (100 ms release) not to zero.
    for (int i = 0; i < (int) (0.005 * 48000); ++i) env.process (0.0f);
    CHECK (env.getEnvelope() < peak);
    CHECK (env.getEnvelope() > 0.2f);
}

TEST_CASE ("Lookahead limiter holds output at or below the ceiling")
{
    dsp::Limiter lim;
    lim.prepare (48000.0, 5.0f);
    lim.setParams (-6.0f, 80.0f);            // ceiling ≈ 0.501 linear
    const float ceiling = std::pow (10.0f, -6.0f / 20.0f);

    SECTION ("a hot sine never exceeds the ceiling")
    {
        float maxOut = 0.0f;
        for (int n = 0; n < 4000; ++n)
        {
            float l = 0.9f * std::sin ((float) n * 0.05f);
            float r = l;
            lim.process (l, r);
            if (n > 480)   // past the lookahead + a little settling
                maxOut = std::max (maxOut, std::max (std::abs (l), std::abs (r)));
        }
        CHECK (maxOut <= ceiling + 1e-4f);
    }

    SECTION ("reports its lookahead plus the true-peak look-ahead as latency (for PDC)")
    {
        CHECK (lim.getLatencySamples() == (int) (0.005 * 48000) + dsp::Limiter::truePeakDelay);
    }

    SECTION ("holds inter-sample (true) peaks to the ceiling")
    {
        // A quarter-sample-rate sine shifted 45 degrees: every sample is only
        // 0.707 of the waveform's real peak, so a sample-peak limiter does not
        // act at all and the reconstructed output overshoots by 3 dB. The
        // output is still that sine, so its true peak is |sample| * sqrt(2).
        const float amplitude = 1.0f;   // 0 dBTP in, ceiling at -6 dB
        float worstSample = 0.0f;
        for (int n = 0; n < 6000; ++n)
        {
            float l = amplitude * std::sin (1.5707963f * (float) n + 0.7853982f), r = l;
            lim.process (l, r);
            if (n > 1000) worstSample = std::max (worstSample, std::abs (l));
        }
        const float truePeak = worstSample * std::sqrt (2.0f);
        CHECK (truePeak <= ceiling * 1.012f);   // within 0.1 dB of the ceiling
    }

    SECTION ("gain is already low enough when a sudden peak arrives (no reliance on the clip)")
    {
        // Silence, then an abrupt hot burst and an isolated spike: the cases a
        // slow attack overshoots. The gain applied to each output sample times
        // the (delayed) input must not exceed the ceiling, i.e. the safety clip
        // never has to act - acting would be audible distortion.
        const int latency = lim.getLatencySamples();
        std::vector<float> input (6000, 0.0f);
        for (int n = 1000; n < 3000; ++n)
            input[(size_t) n] = 0.95f * std::sin ((float) n * 0.7f);
        input[4000] = 1.0f;
        float worst = 0.0f;
        for (int n = 0; n < (int) input.size(); ++n)
        {
            float l = input[(size_t) n], r = l;
            lim.process (l, r);
            const float delayed = n >= latency ? input[(size_t) (n - latency)] : 0.0f;
            worst = std::max (worst, std::abs (delayed) * lim.getGainReduction());
        }
        CHECK (worst <= ceiling * 1.0001f);
    }
}

TEST_CASE ("Biquad lowpass passes DC and rejects Nyquist")
{
    dsp::Biquad lp;
    lp.makeLowpass (48000.0, 1000.0f, 0.707f);

    // DC: unity gain — feed 1.0 until it settles.
    float dc = 0.0f;
    for (int i = 0; i < 2000; ++i) dc = lp.process (1.0f);
    CHECK (dc == Approx (1.0f).margin (0.02f));

    // Nyquist (alternating ±1) is far above 1 kHz → heavily attenuated.
    dsp::Biquad lp2;
    lp2.makeLowpass (48000.0, 1000.0f, 0.707f);
    float nyqMax = 0.0f;
    for (int i = 0; i < 2000; ++i)
    {
        const float y = lp2.process (i % 2 == 0 ? 1.0f : -1.0f);
        if (i > 1000) nyqMax = std::max (nyqMax, std::abs (y));
    }
    CHECK (nyqMax < 0.05f);
}

TEST_CASE ("Biquad notch rejects its centre without changing distant bands")
{
    dsp::Biquad notch;
    notch.makeNotch (48000.0, 1000.0f, 6.0f);
    CHECK (notch.magnitude (1000.0, 48000.0) < 1.0e-4);
    CHECK (notch.magnitude (100.0, 48000.0) > 0.99);
    CHECK (notch.magnitude (10000.0, 48000.0) > 0.99);
}

TEST_CASE ("Mid-side EQ changes only the selected component")
{
    dsp::Biquad midEq;
    midEq.makePeak (48000.0, 1000.0f, 1.0f, 6.0f);
    double midIn = 0.0, midOut = 0.0, sideIn = 0.0, sideOut = 0.0;
    for (int sample = 0; sample < 48000; ++sample)
    {
        const float mid = 0.5f * std::sin (juce::MathConstants<float>::twoPi
            * 1000.0f * (float) sample / 48000.0f);
        const float side = 0.35f * std::sin (juce::MathConstants<float>::twoPi
            * 5000.0f * (float) sample / 48000.0f);
        const float left = mid + side, right = mid - side;
        const float encodedMid = 0.5f * (left + right);
        const float encodedSide = 0.5f * (left - right);
        const float filteredMid = midEq.process (encodedMid);
        const float outLeft = filteredMid + encodedSide;
        const float outRight = filteredMid - encodedSide;
        if (sample > 2048)
        {
            const float decodedMid = 0.5f * (outLeft + outRight);
            const float decodedSide = 0.5f * (outLeft - outRight);
            midIn += (double) encodedMid * encodedMid;
            midOut += (double) decodedMid * decodedMid;
            sideIn += (double) encodedSide * encodedSide;
            sideOut += (double) decodedSide * decodedSide;
        }
    }
    CHECK (std::sqrt (midOut / midIn)
           == Approx (juce::Decibels::decibelsToGain (6.0f)).margin (0.02));
    CHECK (std::sqrt (sideOut / sideIn) == Approx (1.0).margin (1.0e-5));
}

TEST_CASE ("Reverb is dry at mix 0 and grows a decaying tail at mix 1")
{
    SECTION ("mix 0 leaves the signal untouched")
    {
        dsp::Reverb rv;
        rv.prepare (48000.0);
        rv.setParams (0.6f, 0.3f, 1.0f, 0.0f);
        float l = 0.7f, r = -0.4f;
        rv.process (l, r);
        CHECK (l == Approx (0.7f));
        CHECK (r == Approx (-0.4f));
    }

    SECTION ("an impulse produces a tail that decays over time")
    {
        dsp::Reverb rv;
        rv.prepare (48000.0);
        rv.setParams (0.7f, 0.2f, 1.0f, 1.0f);   // fully wet

        double early = 0.0, late = 0.0;
        for (int n = 0; n < 48000; ++n)
        {
            float l = (n == 0 ? 1.0f : 0.0f);
            float r = l;
            rv.process (l, r);
            const double e = (double) l * l + (double) r * r;
            if (n >= 2400  && n < 9600)  early += e;   // ~50–200 ms
            if (n >= 24000 && n < 31200) late  += e;   // ~500–650 ms
        }
        CHECK (early > 0.0);          // there IS a tail
        CHECK (late < early);         // and it decays
    }
}

TEST_CASE ("Oscillator output is bounded and the sine has the right energy")
{
    dsp::Oscillator osc;
    osc.setSampleRate (48000.0);
    osc.setFrequency (220.0f);

    SECTION ("saw stays in range")
    {
        float maxAbs = 0.0f;
        for (int i = 0; i < 4800; ++i)
            maxAbs = std::max (maxAbs, std::abs (osc.next (dsp::Oscillator::Wave::saw)));
        CHECK (maxAbs <= 1.2f);     // PolyBLEP can slightly overshoot ±1
        CHECK (maxAbs > 0.8f);
    }

    SECTION ("a full-scale sine has RMS ≈ 0.707")
    {
        double sumSq = 0.0;
        const int N = 48000;
        for (int i = 0; i < N; ++i)
        {
            const float s = osc.next (dsp::Oscillator::Wave::sine);
            sumSq += (double) s * s;
        }
        CHECK (std::sqrt (sumSq / N) == Approx (0.70710678).margin (0.02));
    }
}

TEST_CASE ("State-variable filter passes DC, rejects highs, resonates")
{
    SECTION ("lowpass passes DC and rejects Nyquist")
    {
        dsp::StateVariableFilter f;
        f.setSampleRate (48000.0);
        f.setParams (1000.0f, 0.0f);

        float dc = 0.0f;
        for (int i = 0; i < 4000; ++i) dc = f.processLowpass (1.0f);
        CHECK (dc == Approx (1.0f).margin (0.02f));

        dsp::StateVariableFilter f2;
        f2.setSampleRate (48000.0);
        f2.setParams (1000.0f, 0.0f);
        float nyq = 0.0f;
        for (int i = 0; i < 4000; ++i)
        {
            const float y = f2.processLowpass (i % 2 == 0 ? 1.0f : -1.0f);
            if (i > 2000) nyq = std::max (nyq, std::abs (y));
        }
        CHECK (nyq < 0.1f);
    }

    SECTION ("resonance lifts the level around the cutoff")
    {
        // Drive both filters at the cutoff frequency; the resonant one should
        // ring louder.
        auto peakAtCutoff = [] (float reso)
        {
            dsp::StateVariableFilter f;
            f.setSampleRate (48000.0);
            f.setParams (1000.0f, reso);
            float maxOut = 0.0f;
            for (int i = 0; i < 4000; ++i)
            {
                const float in = std::sin ((float) i * 2.0f * 3.14159265f * 1000.0f / 48000.0f);
                const float y = f.processLowpass (in);
                if (i > 2000) maxOut = std::max (maxOut, std::abs (y));
            }
            return maxOut;
        };
        CHECK (peakAtCutoff (0.9f) > peakAtCutoff (0.1f));
    }
}

TEST_CASE ("SampleVoice plays at root pitch and transposes by octaves")
{
    // A 1-second 100 Hz sine at 48 kHz as the source sample, root = note 60.
    const int len = 48000;
    juce::AudioBuffer<float> src (1, len);
    for (int i = 0; i < len; ++i)
        src.setSample (0, i, std::sin ((float) i * 2.0f * 3.14159265f * 100.0f / 48000.0f));

    dsp::SampleSettings s;
    s.rootNote = 60;
    s.env = { 0.0f, 0.0f, 1.0f, 0.5f };   // instant attack, full sustain

    auto countZeroCrossings = [&] (int midiNote)
    {
        dsp::SampleVoice v;
        v.setOutputRate (48000.0);
        v.start (&src, 48000.0, midiNote, 1.0f, s);

        juce::AudioBuffer<float> out (1, 24000);   // 0.5 s
        out.clear();
        v.renderAdd (out, 0, 24000);

        int crossings = 0;
        for (int i = 1; i < out.getNumSamples(); ++i)
            if ((out.getSample (0, i - 1) < 0.0f) != (out.getSample (0, i) < 0.0f))
                ++crossings;
        return crossings;
    };

    SECTION ("at the root note the pitch is unchanged (~100 Hz)")
    {
        // 100 Hz over 0.5 s ≈ 50 cycles ≈ 100 zero crossings.
        CHECK (countZeroCrossings (60) == Catch::Approx (100).margin (6));
    }

    SECTION ("an octave up doubles the frequency (≈ 200 Hz)")
    {
        const int root = countZeroCrossings (60);
        const int up   = countZeroCrossings (72);
        CHECK ((double) up == Catch::Approx ((double) root * 2.0).epsilon (0.1));
    }
}

TEST_CASE ("SampleVoice honours separate EXS loop ranges and one-shot note release")
{
    juce::AudioBuffer<float> source (1, 16);
    for (int i = 0; i < source.getNumSamples(); ++i)
        source.setSample (0, i, (float) (i + 1) / 16.0f);
    juce::AudioBuffer<float> output (1, 12);
    output.clear();

    dsp::SampleSettings settings;
    settings.env = { 0.0f, 0.0f, 1.0f, 0.0f };
    settings.loop = true;
    settings.useSeparateLoopRange = true;
    settings.loopStart01 = 0.25;
    settings.loopEnd01 = 0.5;

    dsp::SampleVoice voice;
    voice.setOutputRate (48000.0);
    voice.start (&source, 48000.0, 60, 1.0f, settings);
    voice.renderAdd (output, 0, output.getNumSamples());
    CHECK (output.getSample (0, 8) == Approx (source.getSample (0, 4)).margin (1.0e-5f));
    CHECK (output.getSample (0, 11) == Approx (source.getSample (0, 7)).margin (1.0e-5f));
    CHECK (voice.isActive());

    settings.loop = false;
    settings.oneShot = true;
    dsp::SampleVoice oneShot;
    oneShot.setOutputRate (48000.0);
    oneShot.start (&source, 48000.0, 60, 1.0f, settings);
    oneShot.stop (true);
    CHECK (oneShot.isActive());

    settings.loop = true;
    settings.oneShot = false;
    settings.loopUntilRelease = true;
    dsp::SampleVoice releaseTail;
    releaseTail.setOutputRate (48000.0);
    releaseTail.start (&source, 48000.0, 60, 1.0f, settings);
    releaseTail.stop (true);
    juce::AudioBuffer<float> tail (1, 32);
    tail.clear();
    releaseTail.renderAdd (tail, 0, tail.getNumSamples());
    CHECK_FALSE (releaseTail.isActive());
}

TEST_CASE ("SampleVoice granular clouds are bounded, positioned and block invariant")
{
    constexpr int sourceLength = 48000;
    juce::AudioBuffer<float> source (1, sourceLength);
    for (int sample = 0; sample < sourceLength; ++sample)
        source.setSample (0, sample, sample < sourceLength / 2 ? 0.5f : -0.5f);

    dsp::SampleSettings settings;
    settings.granular = true;
    settings.grainFreeze = true;
    settings.grainSizeMs = 20.0f;
    settings.grainDensity = 40.0f;
    settings.grainSpray01 = 0.0f;
    settings.grainPitchRandom = 0.0f;
    settings.grainStereo = 0.0f;
    settings.env = { 0.0f, 0.0f, 1.0f, 0.1f };

    auto render = [&] (float position, bool chunked, bool stereoSpread)
    {
        auto voiceSettings = settings;
        voiceSettings.grainPosition01 = position;
        voiceSettings.grainStereo = stereoSpread ? 1.0f : 0.0f;
        dsp::SampleVoice voice;
        voice.setOutputRate (48000.0);
        voice.start (&source, 48000.0, 60, 1.0f, voiceSettings);
        juce::AudioBuffer<float> output (stereoSpread ? 2 : 1, 4096);
        output.clear();
        if (! chunked)
            voice.renderAdd (output, 0, output.getNumSamples());
        else
            for (int offset = 0; offset < output.getNumSamples(); offset += 127)
                voice.renderAdd (output, offset,
                    juce::jmin (127, output.getNumSamples() - offset));
        return output;
    };

    const auto early = render (0.2f, false, false);
    const auto late = render (0.8f, false, false);
    CHECK (early.getMagnitude (0, 0, early.getNumSamples()) > 0.1f);
    CHECK (late.getMagnitude (0, 0, late.getNumSamples()) > 0.1f);
    CHECK (early.getSample (0, 3000) > 0.0f);
    CHECK (late.getSample (0, 3000) < 0.0f);

    const auto chunked = render (0.2f, true, false);
    float maximumDifference = 0.0f;
    for (int sample = 0; sample < early.getNumSamples(); ++sample)
        maximumDifference = juce::jmax (maximumDifference,
            std::abs (early.getSample (0, sample) - chunked.getSample (0, sample)));
    CHECK (maximumDifference == Approx (0.0f).margin (1.0e-7f));

    const auto stereo = render (0.4f, false, true);
    REQUIRE (stereo.getNumChannels() == 2);
    float stereoDifference = 0.0f;
    bool allFinite = true;
    for (int sample = 0; sample < stereo.getNumSamples(); ++sample)
    {
        allFinite = allFinite && std::isfinite (stereo.getSample (0, sample))
                              && std::isfinite (stereo.getSample (1, sample));
        stereoDifference += std::abs (stereo.getSample (0, sample)
                                   - stereo.getSample (1, sample));
    }
    CHECK (allFinite);
    CHECK (stereoDifference > 1.0f);
    CHECK (stereo.getMagnitude (0, 0, stereo.getNumSamples()) < 2.0f);
    CHECK (stereo.getMagnitude (1, 0, stereo.getNumSamples()) < 2.0f);

    dsp::SampleVoice responsive;
    responsive.setOutputRate (48000.0);
    auto moving = settings;
    moving.grainPosition01 = 0.2f;
    responsive.start (&source, 48000.0, 60, 1.0f, moving);
    juce::AudioBuffer<float> before (1, 2048), after (1, 4096);
    before.clear(); after.clear();
    responsive.renderAdd (before, 0, before.getNumSamples());
    moving.grainPosition01 = 0.8f;
    responsive.updateGranularSettings (moving);
    responsive.renderAdd (after, 0, after.getNumSamples());
    CHECK (before.getSample (0, 1800) > 0.0f);
    CHECK (after.getSample (0, 3000) < 0.0f);

    auto denseSettings = settings;
    denseSettings.grainSizeMs = 400.0f;
    denseSettings.grainDensity = 80.0f;
    denseSettings.grainSpray01 = 1.0f;
    denseSettings.grainPitchRandom = 24.0f;
    denseSettings.grainStereo = 1.0f;
    dsp::SampleVoice dense;
    dense.setOutputRate (48000.0);
    dense.start (&source, 48000.0, 60, 1.0f, denseSettings);
    juce::AudioBuffer<float> denseOutput (2, 48000);
    denseOutput.clear();
    dense.renderAdd (denseOutput, 0, denseOutput.getNumSamples());
    bool denseFinite = true;
    for (int channel = 0; channel < denseOutput.getNumChannels(); ++channel)
        for (int sample = 0; sample < denseOutput.getNumSamples(); ++sample)
            denseFinite = denseFinite && std::isfinite (denseOutput.getSample (channel, sample));
    CHECK (denseFinite);
    CHECK (denseOutput.getMagnitude (0, 0, denseOutput.getNumSamples()) < 2.0f);
    CHECK (denseOutput.getMagnitude (1, 0, denseOutput.getNumSamples()) < 2.0f);
}

TEST_CASE ("SampleVoice matrix responds to expression and moves grain position")
{
    constexpr int sourceLength = 48000;
    juce::AudioBuffer<float> source (1, sourceLength);
    for (int sample = 0; sample < sourceLength; ++sample)
        source.setSample (0, sample, sample < sourceLength / 2 ? 0.6f : -0.6f);

    dsp::SampleSettings settings;
    settings.granular = true;
    settings.grainFreeze = true;
    settings.grainSizeMs = 30.0f;
    settings.grainDensity = 40.0f;
    settings.grainPosition01 = 0.2f;
    settings.grainSpray01 = 0.0f;
    settings.grainPitchRandom = 0.0f;
    settings.grainStereo = 0.0f;
    settings.velSens = 0.0f;
    settings.env = { 0.0f, 0.0f, 1.0f, 0.1f };
    settings.modSlots[0] = {
        dsp::ModSource::modWheel, dsp::ModDestination::position, 1.0f };

    auto render = [&] (float wheel)
    {
        dsp::SampleVoice voice;
        voice.setOutputRate (48000.0);
        voice.start (&source, 48000.0, 60, 1.0f, settings);
        voice.setExpression (0.0f, wheel, 0.0f, 0.0f);
        juce::AudioBuffer<float> output (1, 4096);
        output.clear();
        voice.renderAdd (output, 0, output.getNumSamples());
        return output;
    };

    const auto wheelDown = render (0.0f);
    const auto wheelUp = render (1.0f);
    CHECK (wheelDown.getSample (0, 3000) > 0.0f);
    CHECK (wheelUp.getSample (0, 3000) < 0.0f);

    settings.granular = false;
    settings.loop = true;
    settings.modSlots[0] = {
        dsp::ModSource::pressure, dsp::ModDestination::level, -1.0f };
    dsp::SampleVoice mutedByPressure;
    mutedByPressure.setOutputRate (48000.0);
    mutedByPressure.start (&source, 48000.0, 60, 1.0f, settings);
    mutedByPressure.setExpression (0.0f, 0.0f, 1.0f, 0.0f);
    juce::AudioBuffer<float> silent (1, 512);
    silent.clear();
    mutedByPressure.renderAdd (silent, 0, silent.getNumSamples());
    CHECK (silent.getMagnitude (0, 0, silent.getNumSamples())
           == Approx (0.0f).margin (1.0e-7f));
}

TEST_CASE ("Sample zones match keys and velocity layers")
{
    std::vector<dsp::SampleZoneSpec> zones {
        { 36, 59, 1, 70, 48, 0, 0.0f, 0.0f },
        { 36, 59, 71, 127, 48, 0, 0.0f, 0.0f },
        { 60, 84, 1, 127, 60, 0, 0.0f, 0.0f }
    };

    CHECK (dsp::selectSampleZone (zones, 48, 40, 0) == 0);
    CHECK (dsp::selectSampleZone (zones, 48, 100, 0) == 1);
    CHECK (dsp::selectSampleZone (zones, 72, 64, 0) == 2);
    CHECK (dsp::selectSampleZone (zones, 20, 64, 0) == -1);
}

TEST_CASE ("Sample zones prefer specific overlaps and rotate round robins")
{
    std::vector<dsp::SampleZoneSpec> zones {
        { 0, 127, 1, 127, 60, 0, 0.0f, 0.0f },   // fallback
        { 60, 60, 1, 127, 60, 3, 0.0f, 0.0f },
        { 60, 60, 1, 127, 60, 3, 0.0f, 0.0f },
        { 60, 60, 1, 127, 60, 3, 0.0f, 0.0f }
    };

    CHECK (dsp::selectSampleZone (zones, 61, 100, 0) == 0);
    CHECK (dsp::selectSampleZone (zones, 60, 100, 0) == 1);
    CHECK (dsp::selectSampleZone (zones, 60, 100, 1) == 2);
    CHECK (dsp::selectSampleZone (zones, 60, 100, 2) == 3);
    CHECK (dsp::selectSampleZone (zones, 60, 100, 3) == 1);

    dsp::SampleZoneSpec reversed { 90, 40, 120, 20, 200, 99, 100.0f, 100.0f };
    reversed.normalize();
    CHECK (reversed.keyLow == 40);
    CHECK (reversed.keyHigh == 90);
    CHECK (reversed.velocityLow == 20);
    CHECK (reversed.velocityHigh == 120);
    CHECK (reversed.rootNote == 127);
    CHECK (reversed.roundRobinGroup == 16);
}

TEST_CASE ("DelayLine delays an impulse by exactly N samples")
{
    dsp::DelayLine line;
    line.prepare (64);
    line.reset();

    std::vector<float> tap;
    for (int i = 0; i < 12; ++i)
    {
        line.write (i == 0 ? 1.0f : 0.0f);   // impulse at step 0
        tap.push_back (line.read (5.0f));     // 5 samples behind
    }

    // The impulse should surface at read step 5 and nowhere near it.
    CHECK (tap[5] == Approx (1.0f).margin (0.001f));
    CHECK (tap[4] == Approx (0.0f).margin (0.001f));
    CHECK (tap[6] == Approx (0.0f).margin (0.001f));
}

TEST_CASE ("DelayLine fractional reads interpolate in the right direction")
{
    // Feed a rising ramp: the sample written k steps ago has value N-1-k, so
    // value-at-delay-d must equal (last written) - d exactly for a linear ramp.
    dsp::DelayLine line;
    line.prepare (64);
    line.reset();
    const int N = 32;
    for (int i = 0; i < N; ++i)
        line.write ((float) i);   // newest sample = 31 at delay 0

    SECTION ("linear read hits the ramp exactly at fractional delays")
    {
        CHECK (line.read (2.25f) == Approx (31.0f - 2.25f).margin (1e-4f));
        CHECK (line.read (7.75f) == Approx (31.0f - 7.75f).margin (1e-4f));
    }

    SECTION ("cubic matches at integer delays and reproduces the ramp between")
    {
        CHECK (line.readCubic (5.0f)  == Approx (31.0f - 5.0f).margin (1e-4f));
        CHECK (line.readCubic (5.5f)  == Approx (31.0f - 5.5f).margin (1e-4f));
        CHECK (line.readCubic (11.3f) == Approx (31.0f - 11.3f).margin (1e-4f));
    }
}

TEST_CASE ("DelayLine cubic beats linear on an off-grid sine")
{
    // Fill with a sine, then compare interpolated reads at fractional delays
    // against the analytic value: Catmull-Rom should track it more closely.
    dsp::DelayLine line;
    line.prepare (256);
    line.reset();
    const int N = 200;
    const double w = 2.0 * 3.14159265358979 * 0.09;   // ~0.09 cycles/sample
    for (int i = 0; i < N; ++i)
        line.write ((float) std::sin (w * (double) i));

    double errLin = 0.0, errCub = 0.0;
    for (int k = 0; k < 40; ++k)
    {
        const float d = 3.0f + (float) k * 0.35f;                 // off-grid delays
        const double exact = std::sin (w * (double) (N - 1 - d));
        errLin += std::abs ((double) line.read (d)      - exact);
        errCub += std::abs ((double) line.readCubic (d) - exact);
    }
    CHECK (errCub < errLin);
    CHECK (errCub / 40.0 < 0.01);   // cubic is genuinely accurate, not just less bad
}

TEST_CASE ("Fade curves: endpoints anchored, midpoints differ by shape")
{
    using namespace dishsoap::dsp;

    // All curves start at 0 and reach 1 (a full fade-in ramp).
    for (int c = 0; c <= 2; ++c)
    {
        CHECK (fadeGain (0.0f, c) == Catch::Approx (0.0f));
        CHECK (fadeGain (1.0f, c) == Catch::Approx (1.0f));
    }

    // Midpoint: linear = 0.5, equal-power = sin(45) ~ 0.707, S-curve = 0.5.
    CHECK (fadeGain (0.5f, (int) FadeCurve::linear)     == Catch::Approx (0.5f));
    CHECK (fadeGain (0.5f, (int) FadeCurve::equalPower) == Catch::Approx (0.70710677f).margin (1e-5));
    CHECK (fadeGain (0.5f, (int) FadeCurve::sCurve)     == Catch::Approx (0.5f));

    // S-curve eases in: shallower than linear early on.
    CHECK (fadeGain (0.25f, (int) FadeCurve::sCurve) < 0.25f);

    // Out of range is clamped.
    CHECK (fadeGain (-1.0f, 1) == Catch::Approx (0.0f));
    CHECK (fadeGain ( 2.0f, 1) == Catch::Approx (1.0f));
}

// ── Time-stretch backend (Signalsmith via IStretcher) ───────────────────────
#include "dsp/IStretcher.h"

namespace
{
    std::vector<float> makeSine (double freq, double sr, int n)
    {
        std::vector<float> v ((size_t) n);
        for (int i = 0; i < n; ++i)
            v[(size_t) i] = 0.5f * (float) std::sin (2.0 * M_PI * freq * (double) i / sr);
        return v;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (float x : v) if (! std::isfinite (x)) return false;
        return true;
    }

    double rms (const float* p, int n)
    {
        double s = 0.0;
        for (int i = 0; i < n; ++i) s += (double) p[i] * p[i];
        return std::sqrt (s / juce::jmax (1, n));
    }

    // Estimate a strong sine's frequency from its zero-crossing rate over the
    // steady-state middle third (avoids the stretcher's latency ramp at the ends).
    double freqByZeroCross (const std::vector<float>& v, double sr)
    {
        const int n = (int) v.size();
        const int a = n / 3, b = 2 * n / 3;
        int crossings = 0;
        for (int i = a + 1; i < b; ++i)
            if ((v[(size_t) i - 1] <= 0.0f) != (v[(size_t) i] <= 0.0f))
                ++crossings;
        const double seconds = (double) (b - a - 1) / sr;
        return (crossings / 2.0) / seconds;
    }

    // Drive the stretcher block-by-block (as the engine will), ratio = out/in.
    std::vector<float> stretchMono (dishsoap::dsp::IStretcher& s,
                                    const std::vector<float>& in, double ratio)
    {
        std::vector<float> out;
        const int N = (int) in.size();
        for (int consumed = 0; consumed < N; )
        {
            const int inN  = juce::jmin (1024, N - consumed);
            const int outN = (int) std::lround ((double) inN * ratio);
            std::vector<float> ob ((size_t) outN, 0.0f);
            const float* inP  = in.data() + consumed;
            float*       obP  = ob.data();
            const float* const inCh[]  = { inP };
            float* const       outCh[] = { obP };
            s.process (inCh, inN, outCh, outN);
            out.insert (out.end(), ob.begin(), ob.end());
            consumed += inN;
        }
        return out;
    }
}

TEST_CASE ("Stretcher: constructs, resets, reports non-negative latency")
{
    auto s = dishsoap::dsp::makeSignalsmithStretcher();
    REQUIRE (s != nullptr);
    s->reset (48000.0, 1);
    CHECK (s->inputLatency()  >= 0);
    CHECK (s->outputLatency() >= 0);
}

TEST_CASE ("Time-stretch by 1.0 keeps length, pitch, and energy")
{
    const double sr = 48000.0;
    const auto in = makeSine (440.0, sr, 48000);   // 1s @ 440 Hz

    auto s = dishsoap::dsp::makeSignalsmithStretcher();
    s->reset (sr, 1);
    auto out = stretchMono (*s, in, 1.0);

    CHECK ((int) out.size() == (int) in.size());
    REQUIRE (allFinite (out));
    // Energy is broadly preserved (phase vocoder isn't bit-exact, but close).
    const double rIn  = rms (in.data(),  (int) in.size());
    const double rOut = rms (out.data(), (int) out.size());
    CHECK (rOut > 0.4 * rIn);
    CHECK (rOut < 1.8 * rIn);
    // Pitch unchanged.
    CHECK (freqByZeroCross (out, sr) == Catch::Approx (440.0).margin (20.0));
}

TEST_CASE ("Time-stretch by 2.0 doubles length but keeps pitch")
{
    const double sr = 48000.0;
    const auto in = makeSine (440.0, sr, 24000);   // 0.5s

    auto s = dishsoap::dsp::makeSignalsmithStretcher();
    s->reset (sr, 1);
    auto out = stretchMono (*s, in, 2.0);

    CHECK ((int) out.size() == 2 * (int) in.size());
    REQUIRE (allFinite (out));
    CHECK (rms (out.data(), (int) out.size()) > 0.1);     // not silent
    // Time-stretch preserves pitch — still ~440 Hz, not transposed.
    CHECK (freqByZeroCross (out, sr) == Catch::Approx (440.0).margin (20.0));
}

TEST_CASE ("Pitch shift up an octave doubles the frequency, same length")
{
    const double sr = 48000.0;
    const auto in = makeSine (440.0, sr, 48000);

    auto s = dishsoap::dsp::makeSignalsmithStretcher();
    s->reset (sr, 1);
    s->setPitchScale (2.0);                 // +1 octave
    auto out = stretchMono (*s, in, 1.0);   // no time change

    CHECK ((int) out.size() == (int) in.size());
    REQUIRE (allFinite (out));
    CHECK (freqByZeroCross (out, sr) == Catch::Approx (880.0).margin (40.0));
}

TEST_CASE ("Realtime pitch shifter reports latency and transposes continuously")
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    const auto input = makeSine (220.0, sr, 48000);
    std::vector<float> output (input.size(), 0.0f);
    dsp::RealtimePitchShifter shifter;
    shifter.prepare (sr, 1);
    shifter.setPitchSemitones (12.0f);
    shifter.setFormantSemitones (0.0f);
    CHECK (shifter.latencySamples() > 0);

    for (int offset = 0; offset < (int) input.size(); offset += block)
    {
        const int count = std::min (block, (int) input.size() - offset);
        const float* in[] { input.data() + offset };
        float* out[] { output.data() + offset };
        shifter.process (in, out, count);
    }

    REQUIRE (allFinite (output));
    CHECK (rms (output.data() + 24000, 12000) > 0.05);
    CHECK (freqByZeroCross (output, sr) == Catch::Approx (440.0).margin (35.0));

    std::vector<float> qualityOutput (input.size(), 0.0f);
    dsp::RealtimePitchShifter qualityShifter;
    qualityShifter.prepare (sr, 1, 120.0, 30.0);
    qualityShifter.setPitchSemitones (12.0f);
    qualityShifter.setFormantSemitones (0.0f);
    CHECK (qualityShifter.latencySamples() > shifter.latencySamples());
    for (int offset = 0; offset < (int) input.size(); offset += block)
    {
        const int count = std::min (block, (int) input.size() - offset);
        const float* in[] { input.data() + offset };
        float* out[] { qualityOutput.data() + offset };
        qualityShifter.process (in, out, count);
    }
    REQUIRE (allFinite (qualityOutput));
    CHECK (rms (qualityOutput.data() + 24000, 12000) > 0.05);
    CHECK (freqByZeroCross (qualityOutput, sr)
           == Catch::Approx (440.0).margin (35.0));
}

#include "dsp/StretchRender.h"

TEST_CASE ("Offline renderStretch: 2x length, pitch preserved")
{
    const double sr = 48000.0;
    const auto sine = makeSine (440.0, sr, 24000);   // 0.5s @ 440 Hz

    juce::AudioBuffer<float> in (1, (int) sine.size());
    std::copy (sine.begin(), sine.end(), in.getWritePointer (0));

    auto out = dishsoap::dsp::renderStretch (in, sr, 2.0);   // twice as long

    CHECK (out.getNumSamples() == 2 * in.getNumSamples());
    std::vector<float> outVec (out.getReadPointer (0),
                               out.getReadPointer (0) + out.getNumSamples());
    REQUIRE (allFinite (outVec));
    CHECK (rms (outVec.data(), (int) outVec.size()) > 0.1);          // not silent
    CHECK (freqByZeroCross (outVec, sr) == Catch::Approx (440.0).margin (20.0));  // pitch kept
}

TEST_CASE ("Offline stretch modes have distinct pitch and timing contracts")
{
    constexpr double sr = 48000.0;
    const auto sine = makeSine (440.0, sr, 24000);
    juce::AudioBuffer<float> in (1, (int) sine.size());
    std::copy (sine.begin(), sine.end(), in.getWritePointer (0));

    for (auto mode : { dsp::StretchMode::poly, dsp::StretchMode::beats,
                       dsp::StretchMode::texture })
    {
        auto out = dsp::renderStretch (in, sr, 1.5, 0.0, mode);
        CHECK (out.getNumSamples() == 36000);
        std::vector<float> samples (out.getReadPointer (0),
                                    out.getReadPointer (0) + out.getNumSamples());
        REQUIRE (allFinite (samples));
        CHECK (rms (samples.data(), (int) samples.size()) > 0.08);
        CHECK (freqByZeroCross (samples, sr) == Catch::Approx (440.0).margin (25.0));
    }

    auto tape = dsp::renderStretch (in, sr, 2.0, 0.0, dsp::StretchMode::tape);
    CHECK (tape.getNumSamples() == 48000);
    std::vector<float> tapeSamples (tape.getReadPointer (0),
                                    tape.getReadPointer (0) + tape.getNumSamples());
    REQUIRE (allFinite (tapeSamples));
    // Half-speed tape doubles length and drops the pitch by an octave.
    CHECK (freqByZeroCross (tapeSamples, sr) == Catch::Approx (220.0).margin (8.0));
}

TEST_CASE ("Variable time-map render pins anchors and changes speed per interval")
{
    constexpr double sr = 48000.0;
    const auto sine = makeSine (440.0, sr, 48000);
    juce::AudioBuffer<float> input (1, (int) sine.size());
    std::copy (sine.begin(), sine.end(), input.getWritePointer (0));

    // First half becomes 1.0 s (half-speed); second half becomes 0.25 s
    // (double-speed). The final anchor is therefore exactly 1.25 seconds.
    const std::vector<dsp::WarpAnchor> map {
        { 0.0, 0.0 }, { 0.5, 1.0 }, { 1.0, 1.25 }
    };
    auto output = dsp::renderTimeMap (input, sr, map, dsp::StretchMode::tape);
    REQUIRE (output.getNumSamples() == 60000);
    std::vector<float> samples (output.getReadPointer (0),
                                output.getReadPointer (0) + output.getNumSamples());
    REQUIRE (allFinite (samples));
    CHECK (rms (samples.data(), (int) samples.size()) > 0.1);

    std::vector<float> slow (samples.begin() + 12000, samples.begin() + 36000);
    std::vector<float> fast (samples.begin() + 50400, samples.begin() + 57600);
    CHECK (freqByZeroCross (slow, sr) == Catch::Approx (220.0).margin (8.0));
    CHECK (freqByZeroCross (fast, sr) == Catch::Approx (880.0).margin (25.0));
}

TEST_CASE ("Variable spectral stretch preserves exact mapped length and finite output")
{
    constexpr double sr = 48000.0;
    const auto sine = makeSine (330.0, sr, 24000);
    juce::AudioBuffer<float> input (1, (int) sine.size());
    std::copy (sine.begin(), sine.end(), input.getWritePointer (0));
    for (auto mode : { dsp::StretchMode::beats, dsp::StretchMode::texture })
    {
        auto output = dsp::renderTimeMap (input, sr,
            { { 0.0, 0.0 }, { 0.10, 0.14 }, { 0.20, 0.25 },
              { 0.35, 0.48 }, { 0.50, 0.65 } }, mode);
        CHECK (output.getNumSamples() == 31200);
        std::vector<float> samples (output.getReadPointer (0),
                                    output.getReadPointer (0) + output.getNumSamples());
        REQUIRE (allFinite (samples));
        CHECK (rms (samples.data(), (int) samples.size()) > 0.05);
        // Short mapped intervals must not trigger Signalsmith exact()'s
        // insufficient-preroll silence path.
        CHECK (rms (samples.data() + 4800, 4800) > 0.02);
        CHECK (rms (samples.data() + 21600, 4800) > 0.02);
        std::vector<float> middle (samples.begin() + 9600, samples.begin() + 21600);
        CHECK (freqByZeroCross (middle, sr) == Catch::Approx (330.0).margin (30.0));
    }
}

TEST_CASE ("Offline pitch shift preserves length and offers formant compensation")
{
    constexpr double sr = 48000.0;
    constexpr int count = 24000;
    juce::AudioBuffer<float> input (1, count);
    auto* samples = input.getWritePointer (0);
    for (int i = 0; i < count; ++i)
    {
        const double phase = 2.0 * M_PI * 110.0 * (double) i / sr;
        float value = 0.0f;
        for (int harmonic = 1; harmonic <= 24; ++harmonic)
        {
            const float formant = std::exp (-0.5f * std::pow (((float) harmonic - 6.0f) / 2.0f, 2.0f))
                                + 0.65f * std::exp (-0.5f * std::pow (((float) harmonic - 15.0f) / 3.0f, 2.0f));
            value += formant * (float) std::sin ((double) harmonic * phase) / 12.0f;
        }
        samples[i] = value;
    }

    auto preserved = dsp::renderPitchShift (input, sr, 12.0, true);
    auto natural = dsp::renderPitchShift (input, sr, 12.0, false);
    CHECK (preserved.getNumSamples() == count);
    CHECK (natural.getNumSamples() == count);

    std::vector<float> preservedSamples (preserved.getReadPointer (0),
                                         preserved.getReadPointer (0) + count);
    std::vector<float> naturalSamples (natural.getReadPointer (0),
                                       natural.getReadPointer (0) + count);
    REQUIRE (allFinite (preservedSamples));
    REQUIRE (allFinite (naturalSamples));
    double difference = 0.0;
    for (int i = count / 3; i < 2 * count / 3; ++i)
        difference += std::abs (preservedSamples[(size_t) i] - naturalSamples[(size_t) i]);
    CHECK (difference / (count / 3) > 1.0e-3);
}

TEST_CASE ("Tempo follow: realistic BPM changes re-time audio, keep pitch")
{
    // Mirrors the engine's warp math: a clip recorded at originalBpm, played at
    // a new project BPM, is baked with timeRatio = originalBpm / newBpm (slower
    // tempo -> longer -> ratio > 1). Pitch must stay put across the change.
    const double sr = 48000.0;
    const auto sine = makeSine (440.0, sr, (int) sr);   // 1s @ 440 Hz, "at 120 BPM"
    juce::AudioBuffer<float> in (1, (int) sine.size());
    std::copy (sine.begin(), sine.end(), in.getWritePointer (0));

    struct Case { double from, to; };
    for (auto c : { Case { 120.0, 90.0 },     // slow down: 1.333x longer
                    Case { 120.0, 150.0 },    // speed up:  0.8x
                    Case { 128.0, 174.0 } })  // house -> DnB
    {
        const double ratio = c.from / c.to;
        auto out = dishsoap::dsp::renderStretch (in, sr, ratio);

        const int expected = (int) std::lround (in.getNumSamples() * ratio);
        CHECK (out.getNumSamples() == expected);            // re-timed to the new tempo

        std::vector<float> v (out.getReadPointer (0),
                              out.getReadPointer (0) + out.getNumSamples());
        REQUIRE (allFinite (v));
        CHECK (rms (v.data(), (int) v.size()) > 0.1);       // not silent
        CHECK (freqByZeroCross (v, sr) == Catch::Approx (440.0).margin (20.0));  // pitch kept
    }
}

// ── Windowed-sinc resampler ─────────────────────────────────────────────────
#include "dsp/Resampler.h"

TEST_CASE ("Sinc interpolator: exact at integer positions, preserves DC")
{
    dishsoap::dsp::SincInterpolator interp;

    std::vector<float> ramp (64);
    for (int i = 0; i < 64; ++i) ramp[(size_t) i] = (float) i;

    // Integer positions return the exact sample.
    CHECK (interp.read (ramp.data(), 64, 20.0) == Catch::Approx (20.0f).margin (1e-4));
    CHECK (interp.read (ramp.data(), 64, 33.0) == Catch::Approx (33.0f).margin (1e-4));

    // Constant signal in, same constant out (unity DC gain) — checked mid-buffer.
    std::vector<float> dc (64, 0.7f);
    CHECK (interp.read (dc.data(), 64, 30.5) == Catch::Approx (0.7f).margin (1e-3));
}

TEST_CASE ("Sinc interpolator: reconstructs a sine between samples accurately")
{
    dishsoap::dsp::SincInterpolator interp;

    const double sr = 48000.0, freq = 1000.0;
    const int n = 2048;
    std::vector<float> sine ((size_t) n);
    for (int i = 0; i < n; ++i)
        sine[(size_t) i] = 0.5f * (float) std::sin (2.0 * M_PI * freq * i / sr);

    // Read at fractional positions across the steady middle; compare to analytic.
    double err = 0.0; int count = 0;
    for (double p = 100.5; p < n - 100; p += 1.0)
    {
        const float got  = interp.read (sine.data(), n, p);
        const float want = 0.5f * (float) std::sin (2.0 * M_PI * freq * p / sr);
        err += (double) (got - want) * (got - want);
        ++count;
    }
    const double rmsErr = std::sqrt (err / count);
    CHECK (rmsErr < 0.005);   // well under the linear-interp error for this case
}

// ── Audio-edit offline ops (Phase 18A) ───────────────────────────────────────
TEST_CASE ("removeDcOffset re-centres each channel to zero mean")
{
    juce::AudioBuffer<float> b (2, 1000);
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        b.setSample (0, i, std::sin (0.05f * (float) i) + 0.3f);   // +0.3 DC bias
        b.setSample (1, i, std::sin (0.07f * (float) i) - 0.2f);   // -0.2 DC bias
    }
    audioedit::removeDcOffset (b);

    for (int ch = 0; ch < 2; ++ch)
    {
        double mean = 0.0;
        for (int i = 0; i < b.getNumSamples(); ++i) mean += b.getSample (ch, i);
        mean /= b.getNumSamples();
        CHECK (std::abs (mean) < 1.0e-5);
    }
}

TEST_CASE ("invertPhase flips polarity sample-for-sample")
{
    juce::AudioBuffer<float> b (1, 8), ref (1, 8);
    for (int i = 0; i < 8; ++i) { const float v = 0.1f * (float) i - 0.3f; b.setSample (0, i, v); ref.setSample (0, i, v); }
    audioedit::invertPhase (b);
    for (int i = 0; i < 8; ++i)
        CHECK (b.getSample (0, i) == Approx (-ref.getSample (0, i)));
}

TEST_CASE ("normalize scales the peak to the requested target dB")
{
    juce::AudioBuffer<float> b (1, 16);
    for (int i = 0; i < 16; ++i) b.setSample (0, i, 0.25f * std::sin (0.4f * (float) i));  // quiet
    audioedit::normalize (b, -6.0f);
    const float peak = b.getMagnitude (0, 0, b.getNumSamples());
    CHECK (peak == Approx (juce::Decibels::decibelsToGain (-6.0f)).margin (0.01));
}

TEST_CASE ("trimSilence crops leading and trailing silence to the loud core")
{
    juce::AudioBuffer<float> b (1, 1000);
    b.clear();
    // Loud content only in [300, 700); rest is silence.
    for (int i = 300; i < 700; ++i) b.setSample (0, i, 0.5f * std::sin (0.3f * (float) i));
    auto out = audioedit::trimSilence (b, -60.0f);

    CHECK (out.getNumSamples() == 400);                               // 700 - 300
    CHECK (out.getMagnitude (0, 0, out.getNumSamples()) > 0.4f);      // kept the loud part
    CHECK (std::abs (out.getSample (0, 0)) > 0.0f);                   // starts on content, not silence
}

TEST_CASE ("trimSilence on an all-silent buffer collapses to one sample")
{
    juce::AudioBuffer<float> b (2, 500);
    b.clear();
    auto out = audioedit::trimSilence (b, -60.0f);
    CHECK (out.getNumSamples() == 1);
}

TEST_CASE ("nearestZeroCrossing snaps to a real sign change near the index")
{
    juce::AudioBuffer<float> b (1, 2000);
    for (int i = 0; i < 2000; ++i) b.setSample (0, i, std::sin (juce::MathConstants<float>::twoPi * (float) i / 100.0f));

    // Pick a sample mid-rise (not a crossing) and snap it.
    const int idx = 25;                            // quarter-cycle in → near the peak, not a crossing
    const int z   = audioedit::nearestZeroCrossing (b, 0, idx);

    // The returned index must straddle zero (sign change between z-1 and z).
    REQUIRE (z >= 1);
    const float a = b.getSample (0, z - 1), c = b.getSample (0, z);
    CHECK ((a <= 0.0f) != (c < 0.0f));             // opposite signs across the boundary
    CHECK (std::abs (z - idx) <= 100);             // and it's nearby
}

// ── Profile-based noise reduction (Phase 18B) ────────────────────────────────
namespace { inline float bufRms (const juce::AudioBuffer<float>& b) {
    double s = 0.0; int c = 0;
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        for (int i = 0; i < b.getNumSamples(); ++i) { const float v = b.getSample (ch, i); s += (double) v * v; ++c; }
    return c ? (float) std::sqrt (s / c) : 0.0f;
} }

TEST_CASE ("noiseReduce drops a learned noise floor substantially")
{
    // Deterministic white-ish noise so the test is reproducible.
    unsigned seed = 22221u;
    auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return ((float) ((seed >> 9) & 0x7fffff) / 4194304.0f) - 1.0f; };
    juce::AudioBuffer<float> noise (1, 16384);
    for (int i = 0; i < noise.getNumSamples(); ++i) noise.setSample (0, i, 0.1f * rnd());

    auto prof = audioedit::computeNoiseProfile (noise, 2048);
    auto out  = audioedit::noiseReduce (noise, prof, 1.5f);

    CHECK (bufRms (out) < 0.5f * bufRms (noise));   // its own noise spectrum, subtracted → much quieter
}

TEST_CASE ("noiseReduce with amount 0 passes a tone through (unity in the interior)")
{
    juce::AudioBuffer<float> tone (1, 16384);
    for (int i = 0; i < tone.getNumSamples(); ++i)
        tone.setSample (0, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * 440.0f * (float) i / 44100.0f));

    audioedit::NoiseProfile prof; prof.fftSize = 2048; prof.mag.assign (1025, 0.0f);
    auto out = audioedit::noiseReduce (tone, prof, 0.0f);

    // Compare a mid section (away from the windowed edges).
    double err = 0.0; int c = 0;
    for (int i = 4000; i < 12000; ++i) { const float e = out.getSample (0, i) - tone.getSample (0, i); err += (double) e * e; ++c; }
    CHECK (std::sqrt (err / c) < 0.02f);
}

// ── De-click / de-clip restoration (Phase 18C) ───────────────────────────────
TEST_CASE ("deClick removes injected spikes and restores the underlying signal")
{
    juce::AudioBuffer<float> clean (1, 4000), b (1, 4000);
    for (int i = 0; i < 4000; ++i)
    {
        const float v = 0.4f * std::sin (juce::MathConstants<float>::twoPi * 200.0f * (float) i / 44100.0f);
        clean.setSample (0, i, v); b.setSample (0, i, v);
    }
    // Inject clicks (sharp outliers) at a few spots.
    b.setSample (0, 1000,  0.99f);
    b.setSample (0, 1001, -0.97f);
    b.setSample (0, 2500,  0.95f);

    const int fixed = audioedit::deClick (b, 4.0f);
    CHECK (fixed >= 2);
    CHECK (std::abs (b.getSample (0, 1000) - clean.getSample (0, 1000)) < 0.1f);
    CHECK (std::abs (b.getSample (0, 2500) - clean.getSample (0, 2500)) < 0.1f);
}

TEST_CASE ("deClip reconstructs a peak above the clip ceiling")
{
    juce::AudioBuffer<float> b (1, 4000);
    for (int i = 0; i < 4000; ++i)   // a sine driven past ±0.8 and hard-clipped there
    {
        const float v = 1.3f * std::sin (juce::MathConstants<float>::twoPi * 100.0f * (float) i / 44100.0f);
        b.setSample (0, i, juce::jlimit (-0.8f, 0.8f, v));
    }
    const int fixed = audioedit::deClip (b, 0.78f);
    CHECK (fixed > 0);
    CHECK (b.getMagnitude (0, 0, b.getNumSamples()) > 0.8f);   // rebuilt a peak past the ceiling
}

TEST_CASE ("LFO shapes are bounded, periodic, and phase-aligned")
{
    using dsp::LfoShape;
    using dsp::lfoValueBipolar;
    using dsp::lfoValue;

    SECTION ("all shapes stay within [-1, 1]")
    {
        for (auto shape : { LfoShape::sine, LfoShape::triangle, LfoShape::saw,
                            LfoShape::square, LfoShape::random })
            for (int i = 0; i < 200; ++i)
            {
                const double c = (double) i * 0.037;
                const float v = lfoValueBipolar (shape, c);
                CHECK (v >= -1.0f);
                CHECK (v <=  1.0f);
            }
    }

    SECTION ("period: value repeats every whole cycle")
    {
        for (auto shape : { LfoShape::sine, LfoShape::triangle, LfoShape::saw })
            CHECK (lfoValueBipolar (shape, 0.3) == Approx (lfoValueBipolar (shape, 7.3)).margin (1e-9));
    }

    SECTION ("sine/triangle share the same key phases")
    {
        for (auto shape : { LfoShape::sine, LfoShape::triangle })
        {
            CHECK (lfoValueBipolar (shape, 0.0)  == Approx (0.0f).margin (1e-6));
            CHECK (lfoValueBipolar (shape, 0.25) == Approx (1.0f).margin (1e-6));
            CHECK (lfoValueBipolar (shape, 0.5)  == Approx (0.0f).margin (1e-6));
            CHECK (lfoValueBipolar (shape, 0.75) == Approx (-1.0f).margin (1e-6));
        }
    }

    SECTION ("square jumps at the half cycle")
    {
        CHECK (lfoValueBipolar (LfoShape::square, 0.1) == Approx (1.0f));
        CHECK (lfoValueBipolar (LfoShape::square, 0.9) == Approx (-1.0f));
    }

    SECTION ("random is sample-and-hold: constant within a cycle, deterministic")
    {
        const float a = lfoValueBipolar (LfoShape::random, 3.1);
        CHECK (lfoValueBipolar (LfoShape::random, 3.9) == Approx (a));   // held across the cycle
        CHECK (lfoValueBipolar (LfoShape::random, 3.1) == Approx (a));   // reproducible
    }

    SECTION ("unipolar maps [-1,1] to [0,1]")
    {
        CHECK (lfoValue (LfoShape::saw, 0.0, false) == Approx (0.0f).margin (1e-6));   // -1 → 0
        CHECK (lfoValue (LfoShape::saw, 0.999, false) > 0.99f);                        // ~+1 → ~1
    }

    SECTION ("string lookup picks the right shape")
    {
        CHECK (dsp::lfoShapeFromString ("sine")     == LfoShape::sine);
        CHECK (dsp::lfoShapeFromString ("triangle") == LfoShape::triangle);
        CHECK (dsp::lfoShapeFromString ("saw")      == LfoShape::saw);
        CHECK (dsp::lfoShapeFromString ("square")   == LfoShape::square);
        CHECK (dsp::lfoShapeFromString ("random")   == LfoShape::random);
    }
}

TEST_CASE ("3-band LR4 split with low-band allpass recombines flat")
{
    // Mirrors the Imager's crossover: LR4 low/high split at xLo, the high path
    // split again at xHi, and the low band phase-aligned through a 2nd-order
    // allpass at xHi. Summing the three bands should reproduce the input level
    // across the spectrum (the un-corrected version dips around xHi).
    const double sr = 48000.0;
    const float xLo = 200.0f, xHi = 2000.0f;

    for (double freq : { 60.0, 200.0, 800.0, 1400.0, 2000.0, 3000.0, 8000.0 })
    {
        dsp::Biquad lpLoA, lpLoB, hpLoA, hpLoB, lpHiA, lpHiB, hpHiA, hpHiB, loAp;
        lpLoA.makeLowpass  (sr, xLo, 0.707f); lpLoB.makeLowpass  (sr, xLo, 0.707f);
        hpLoA.makeHighpass (sr, xLo, 0.707f); hpLoB.makeHighpass (sr, xLo, 0.707f);
        lpHiA.makeLowpass  (sr, xHi, 0.707f); lpHiB.makeLowpass  (sr, xHi, 0.707f);
        hpHiA.makeHighpass (sr, xHi, 0.707f); hpHiB.makeHighpass (sr, xHi, 0.707f);
        loAp.makeAllpass   (sr, xHi, 0.707f);

        const double w = 2.0 * 3.14159265358979 * freq / sr;
        float peak = 0.0f;
        for (int i = 0; i < 4000; ++i)
        {
            const float x = (float) std::sin (w * (double) i);
            const float lo  = loAp.process (lpLoB.process (lpLoA.process (x)));
            const float hp  = hpLoB.process (hpLoA.process (x));
            const float mid = lpHiB.process (lpHiA.process (hp));
            const float hi  = hpHiB.process (hpHiA.process (hp));
            const float sum = lo + mid + hi;
            if (i > 3000)   // steady state only
                peak = std::max (peak, std::abs (sum));
        }
        // Flat within ~0.5 dB (1 dB at the crossover corners would fail the
        // un-corrected topology, which dips ~3 dB near xHi).
        CHECK (peak > 0.944f);   // -0.5 dB
        CHECK (peak < 1.06f);    // +0.5 dB
    }
}

TEST_CASE ("FdnReverb: stable, decaying, freeze holds energy")
{
    const double sr = 44100.0;

    auto windowEnergy = [] (const std::vector<float>& v, size_t from, size_t len)
    {
        double e = 0.0;
        for (size_t i = from; i < from + len && i < v.size(); ++i)
            e += (double) v[i] * (double) v[i];
        return e;
    };

    SECTION ("impulse energy decays and never blows up at max decay + mod")
    {
        dsp::FdnReverb rv;
        rv.prepare (sr);
        rv.setParams (1.0f, 0.2f, 1.0f, 1.0f);   // max decay, wet-only
        rv.setRoomSize (1.0f);
        rv.setModulation (8.0f);
        rv.setPredelaySamples (0);
        rv.setLowCut (20.0f);
        rv.setFreeze (false);

        const int total = (int) (10.0 * sr);      // 10 seconds
        std::vector<float> tail ((size_t) total);
        for (int i = 0; i < total; ++i)
        {
            float l = (i == 0 ? 1.0f : 0.0f), r = l;
            rv.process (l, r);
            tail[(size_t) i] = 0.5f * (l + r);
            REQUIRE (std::isfinite (l));
        }

        // Later windows must not exceed earlier ones by any real margin
        // (allow tiny wiggle for modulation), and the far tail must be quiet
        // relative to the early field.
        const size_t win = (size_t) (0.5 * sr);
        const double e0 = windowEnergy (tail, (size_t) (0.5 * sr), win);
        const double e5 = windowEnergy (tail, (size_t) (5.0 * sr), win);
        const double e9 = windowEnergy (tail, (size_t) (9.0 * sr), win);
        CHECK (e5 < e0 * 1.05);
        CHECK (e9 < e5 * 1.05);
        CHECK (e9 < e0);
    }

    SECTION ("T60 lands in the right decade")
    {
        dsp::FdnReverb rv;
        rv.prepare (sr);
        rv.setParams (0.5f, 0.0f, 1.0f, 1.0f);    // T60 = 0.2*60^0.5 ~ 1.55 s
        rv.setRoomSize (0.7f);
        rv.setModulation (0.0f);
        rv.setPredelaySamples (0);
        rv.setLowCut (20.0f);
        rv.setFreeze (false);

        const int total = (int) (4.0 * sr);
        std::vector<float> tail ((size_t) total);
        for (int i = 0; i < total; ++i)
        {
            float l = (i == 0 ? 1.0f : 0.0f), r = l;
            rv.process (l, r);
            tail[(size_t) i] = 0.5f * (l + r);
        }

        // Energy at ~T60/2 vs the early field should be down roughly 30 dB
        // (half the 60 dB decay). Accept a generous band: -20..-45 dB.
        const size_t win = (size_t) (0.2 * sr);
        const double e0 = windowEnergy (tail, (size_t) (0.1 * sr), win);
        const double eH = windowEnergy (tail, (size_t) (0.85 * sr), win);
        const double drop = 10.0 * std::log10 (eH / e0);
        CHECK (drop < -15.0);
        CHECK (drop > -50.0);
    }

    SECTION ("freeze sustains the field")
    {
        dsp::FdnReverb rv;
        rv.prepare (sr);
        rv.setParams (0.6f, 0.3f, 1.0f, 1.0f);
        rv.setRoomSize (0.8f);
        rv.setModulation (0.0f);
        rv.setPredelaySamples (0);
        rv.setLowCut (20.0f);
        rv.setFreeze (false);

        // Excite for 0.2 s, then freeze.
        for (int i = 0; i < (int) (0.2 * sr); ++i)
        { float l = (i % 97 == 0 ? 0.5f : 0.0f), r = l; rv.process (l, r); }
        rv.setFreeze (true);

        const int total = (int) (4.0 * sr);
        std::vector<float> tail ((size_t) total);
        for (int i = 0; i < total; ++i)
        { float l = 0.0f, r = 0.0f; rv.process (l, r); tail[(size_t) i] = 0.5f * (l + r); REQUIRE (std::isfinite (l)); }

        const size_t win = (size_t) (0.5 * sr);
        const double early = windowEnergy (tail, 0, win);
        const double late  = windowEnergy (tail, (size_t) (3.0 * sr), win);
        CHECK (late > early * 0.5);   // holds within ~3 dB over 3 s
        CHECK (late < early * 2.0);   // ...and doesn't grow either
    }
}

// ── Wavetable oscillator ─────────────────────────────────────────────────────
#include "dsp/WavetableOsc.h"

TEST_CASE ("Wavetables: factory tables build, mips thin out, playback is sane")
{
    using namespace dishsoap::dsp;
    const auto& tables = factoryWavetables();
    REQUIRE (tables.size() == 5);

    for (const auto& t : tables)
    {
        REQUIRE ((int) t.mips.size() == Wavetable::numMips);

        // Every frame is normalized (mip 0 peak ~1) and finite.
        for (int f = 0; f < Wavetable::numFrames; ++f)
        {
            float peak = 0.0f;
            const float* d = t.frame (0, f);
            for (int n = 0; n < Wavetable::frameLen; ++n)
            {
                REQUIRE (std::isfinite (d[n]));
                peak = juce::jmax (peak, std::abs (d[n]));
            }
            CHECK (peak == Catch::Approx (1.0f).margin (1.0e-3));
        }

        // Higher mips only REMOVE harmonics: energy must not grow.
        for (int mip = 1; mip < Wavetable::numMips; ++mip)
        {
            double e0 = 0.0, e1 = 0.0;
            const float* a = t.frame (mip - 1, 0);
            const float* b = t.frame (mip, 0);
            for (int n = 0; n < Wavetable::frameLen; ++n) { e0 += a[n] * a[n]; e1 += b[n] * b[n]; }
            CHECK (e1 <= e0 * 1.05 + 1.0e-6);
        }
    }

    // Oscillator: bounded, non-silent, and morph position changes the shape.
    WavetableOscillator osc;
    osc.setSampleRate (48000.0);
    osc.setTable (&tables[0]);
    osc.setFrequency (220.0f);
    osc.reset();

    float peak = 0.0f;
    double diff = 0.0;
    for (int n = 0; n < 4800; ++n)
    {
        const float lo = osc.next (0.0f);
        peak = juce::jmax (peak, std::abs (lo));
        REQUIRE (std::isfinite (lo));
    }
    osc.reset();
    WavetableOscillator osc2;
    osc2.setSampleRate (48000.0);
    osc2.setTable (&tables[0]);
    osc2.setFrequency (220.0f);
    osc2.reset();
    for (int n = 0; n < 4800; ++n)
        diff += std::abs (osc.next (0.0f) - osc2.next (1.0f));   // sine vs square end

    CHECK (peak > 0.5f);
    CHECK (peak < 1.2f);
    CHECK (diff / 4800.0 > 0.05);   // the morph really changes the waveform
}

TEST_CASE ("Pan law: each law has its own centre attenuation")
{
    using dishsoap::dsp::PanLaw;
    using dishsoap::dsp::panGains;
    float l = 0.0f, r = 0.0f;

    auto centreDb = [&] (PanLaw law)
    {
        panGains (0.0f, law, l, r);
        CHECK (l == Approx (r).margin (1e-6f));       // symmetric at centre
        return 20.0f * std::log10 (std::max (l, 1e-9f));
    };

    CHECK (centreDb (PanLaw::zeroDb)  == Approx (0.0f).margin (0.05f));
    CHECK (centreDb (PanLaw::minus3)  == Approx (-3.0f).margin (0.05f));
    CHECK (centreDb (PanLaw::minus45) == Approx (-4.5f).margin (0.15f));
    CHECK (centreDb (PanLaw::minus6)  == Approx (-6.0f).margin (0.05f));

    SECTION ("every law reaches unity at its own hard side and silence at the other")
    {
        for (auto law : { PanLaw::zeroDb, PanLaw::minus3, PanLaw::minus45, PanLaw::minus6 })
        {
            panGains (-1.0f, law, l, r);
            CHECK (l == Approx (1.0f).margin (1e-5f));
            CHECK (r == Approx (0.0f).margin (1e-5f));

            panGains (1.0f, law, l, r);
            CHECK (l == Approx (0.0f).margin (1e-5f));
            CHECK (r == Approx (1.0f).margin (1e-5f));
        }
    }

    SECTION ("-6 dB keeps the MONO SUM flat; -3 dB does not")
    {
        // This is the actual reason to choose one over the other.
        auto sumAt = [&] (float pan, PanLaw law) { panGains (pan, law, l, r); return l + r; };
        CHECK (sumAt (0.0f, PanLaw::minus6) == Approx (sumAt (-1.0f, PanLaw::minus6)).margin (1e-5f));
        CHECK (sumAt (0.0f, PanLaw::minus3) > sumAt (-1.0f, PanLaw::minus3) + 0.1f);
    }

    SECTION ("-3 dB keeps POWER flat across the sweep; -6 dB does not")
    {
        auto powerAt = [&] (float pan, PanLaw law) { panGains (pan, law, l, r); return l * l + r * r; };
        CHECK (powerAt (0.0f, PanLaw::minus3) == Approx (powerAt (-1.0f, PanLaw::minus3)).margin (1e-5f));
        CHECK (powerAt (0.0f, PanLaw::minus6) < powerAt (-1.0f, PanLaw::minus6) - 0.1f);
    }
}

TEST_CASE ("Strip silence: finding the spans worth cutting")
{
    using namespace dishsoap::audioedit;
    constexpr double sr = 1000.0;   // 1 sample = 1 ms, so the maths reads plainly

    // Build: 1 s of tone, 1 s of silence, 1 s of tone.
    auto make = [&] (int channels)
    {
        juce::AudioBuffer<float> b (channels, 3000);
        b.clear();
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < 1000; ++i)
            {
                b.setSample (ch, i, 0.5f);
                b.setSample (ch, i + 2000, 0.5f);
            }
        return b;
    };

    SECTION ("finds the gap, padded in from both edges")
    {
        const auto spans = findSilentSpans (make (1), sr, -48.0f, 0.4, 0.02);
        REQUIRE (spans.size() == 1);
        CHECK (spans[0].start == Approx (1.02));   // 1.0 + 20 ms of pad kept
        CHECK (spans[0].end   == Approx (1.98));   // 2.0 - 20 ms of pad kept
    }

    SECTION ("ignores gaps shorter than the minimum")
    {
        // The same buffer with a 1 s gap, asked for a 2 s minimum: nothing.
        CHECK (findSilentSpans (make (1), sr, -48.0f, 2.0, 0.02).empty());
    }

    SECTION ("signal on ONE channel is not silence")
    {
        // Stereo, with the gap filled on the right channel only. Cutting that
        // would delete real audio, which is the worst bug this could have.
        auto b = make (2);
        for (int i = 1000; i < 2000; ++i)
            b.setSample (1, i, 0.5f);
        CHECK (findSilentSpans (b, sr, -48.0f, 0.4, 0.02).empty());
    }

    SECTION ("threshold decides what counts as quiet")
    {
        // Fill the gap with -60 dB noise floor: silent at -48, not at -72.
        auto b = make (1);
        const float floorGain = juce::Decibels::decibelsToGain (-60.0f);
        for (int i = 1000; i < 2000; ++i)
            b.setSample (0, i, floorGain);

        CHECK (findSilentSpans (b, sr, -48.0f, 0.4, 0.02).size() == 1);
        CHECK (findSilentSpans (b, sr, -72.0f, 0.4, 0.02).empty());
    }

    SECTION ("a span shorter than its own padding is not a cut")
    {
        // 1 s gap, but 600 ms of padding either side would leave nothing.
        CHECK (findSilentSpans (make (1), sr, -48.0f, 0.4, 0.6).empty());
    }

    SECTION ("silence running to the end of the buffer is still found")
    {
        juce::AudioBuffer<float> b (1, 2000);
        b.clear();
        for (int i = 0; i < 1000; ++i) b.setSample (0, i, 0.5f);
        const auto spans = findSilentSpans (b, sr, -48.0f, 0.4, 0.02);
        REQUIRE (spans.size() == 1);
        CHECK (spans[0].start == Approx (1.02));
    }
}

TEST_CASE ("Region cut and paste")
{
    using namespace dishsoap::audioedit;

    // A ramp, so every sample identifies its own original position.
    auto ramp = [] (int chans, int n)
    {
        juce::AudioBuffer<float> b (chans, n);
        for (int ch = 0; ch < chans; ++ch)
            for (int i = 0; i < n; ++i)
                b.setSample (ch, i, (float) i);
        return b;
    };

    SECTION ("removeRange closes the gap rather than leaving a hole")
    {
        const auto out = removeRange (ramp (1, 10), 3, 4);   // drop 3,4,5,6
        REQUIRE (out.getNumSamples() == 6);
        CHECK (out.getSample (0, 2) == Approx (2.0f));
        CHECK (out.getSample (0, 3) == Approx (7.0f));   // 7 moved up to fill it
    }

    SECTION ("removing nothing, or past the end, is a no-op")
    {
        CHECK (removeRange (ramp (1, 10), 3, 0).getNumSamples() == 10);
        CHECK (removeRange (ramp (1, 10), 20, 5).getNumSamples() == 10);
    }

    SECTION ("insertAt splices in and pushes the rest later")
    {
        juce::AudioBuffer<float> clip (1, 2);
        clip.setSample (0, 0, -1.0f);
        clip.setSample (0, 1, -2.0f);

        const auto out = insertAt (ramp (1, 5), clip, 2);
        REQUIRE (out.getNumSamples() == 7);
        CHECK (out.getSample (0, 1) == Approx (1.0f));
        CHECK (out.getSample (0, 2) == Approx (-1.0f));
        CHECK (out.getSample (0, 3) == Approx (-2.0f));
        CHECK (out.getSample (0, 4) == Approx (2.0f));   // pushed later, not overwritten
    }

    SECTION ("mono pasted into stereo lands on BOTH sides")
    {
        // Filling the missing channel with silence would paste one-sided audio,
        // which sounds like a fault rather than an edit.
        juce::AudioBuffer<float> mono (1, 2);
        mono.setSample (0, 0, -1.0f);
        mono.setSample (0, 1, -2.0f);

        const auto out = insertAt (ramp (2, 4), mono, 1);
        REQUIRE (out.getNumChannels() == 2);
        CHECK (out.getSample (0, 1) == Approx (-1.0f));
        CHECK (out.getSample (1, 1) == Approx (-1.0f));
    }

    SECTION ("pasting an empty clip changes nothing")
    {
        juce::AudioBuffer<float> empty (1, 0);
        CHECK (insertAt (ramp (1, 4), empty, 2).getNumSamples() == 4);
    }
}

TEST_CASE ("Tempo guess from loop length")
{
    using namespace dishsoap::audioedit;

    SECTION ("a clean loop reads its exact tempo")
    {
        // 2 bars of 4/4 at 120 bpm = 4 seconds.
        const auto g = guessTempoFromLength (4.0);
        CHECK (g.bpm == Approx (120.0));
        CHECK (g.bars == 2);
        CHECK (g.isConfident);
    }

    SECTION ("it prefers a musical tempo over an arithmetically valid one")
    {
        // 8 seconds fits 1 bar at 30 (out of range), 2 bars at 60, 4 at 120,
        // 8 at 240 (out of range). 120 is the one anyone means.
        const auto g = guessTempoFromLength (8.0);
        CHECK (g.bpm == Approx (120.0));
        CHECK (g.bars == 4);
    }

    SECTION ("a chopped loop reports a tempo but not confidence")
    {
        const auto g = guessTempoFromLength (4.13);
        CHECK (g.bpm > 0.0);
        CHECK (! g.isConfident);   // not a whole-number tempo
    }

    SECTION ("nothing plausible gives zero rather than a guess")
    {
        // A 0.1 s one-shot cannot be a loop at any sane tempo.
        CHECK (guessTempoFromLength (0.1).bpm == Approx (0.0));
        CHECK (guessTempoFromLength (0.0).bpm == Approx (0.0));
        CHECK (guessTempoFromLength (-3.0).bpm == Approx (0.0));
    }

    SECTION ("waltz time is reachable")
    {
        // 4 bars of 3/4 at 120 = 6 seconds.
        const auto g = guessTempoFromLength (6.0, 3);
        CHECK (g.bpm == Approx (120.0));
    }
}

TEST_CASE ("Audio tempo detection finds periodic onsets and rejects silence")
{
    static constexpr double rate = 48000.0;
    auto pulseTrain = [] (double bpm)
    {
        juce::AudioBuffer<float> audio (1, (int) (rate * 8.0));
        audio.clear();
        const int spacing = (int) std::round (rate * 60.0 / bpm);
        for (int start = spacing / 2, beat = 0; start < audio.getNumSamples();
             start += spacing, ++beat)
            for (int i = 0; i < 1200 && start + i < audio.getNumSamples(); ++i)
                audio.addSample (0, start + i,
                    (beat % 4 == 0 ? 1.0f : 0.65f) * std::exp (-(float) i / 130.0f));
        return audio;
    };

    const auto at120 = dishsoap::dsp::detectTempo (pulseTrain (120.0), rate);
    REQUIRE (at120.isValid());
    CHECK (at120.bpm == Approx (120.0).margin (1.0));
    CHECK (at120.confidence > 0.15f);

    const auto at90 = dishsoap::dsp::detectTempo (pulseTrain (90.0), rate);
    REQUIRE (at90.isValid());
    CHECK (at90.bpm == Approx (90.0).margin (1.0));

    juce::AudioBuffer<float> silence (2, (int) (rate * 4.0));
    silence.clear();
    CHECK_FALSE (dishsoap::dsp::detectTempo (silence, rate).isValid());
}

// ── Tuner pitch detection ───────────────────────────────────────────────────
TEST_CASE ("Vocal analysis separates pitched notes and sibilant consonants",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int firstLength = 12000;
    constexpr int consonantLength = 4800;
    constexpr int secondLength = 13440;
    std::vector<float> signal ((size_t) (firstLength + consonantLength + secondLength));
    double phase = 0.0;
    for (int index = 0; index < firstLength; ++index)
    {
        const double vibrato = 0.11 * std::sin (2.0 * M_PI * 5.1 * index / sampleRate);
        const double hz = 220.0 * std::pow (2.0, vibrato / 12.0);
        phase += 2.0 * M_PI * hz / sampleRate;
        signal[(size_t) index] = 0.24f * (float) std::sin (phase)
            + 0.07f * (float) std::sin (2.0 * phase);
    }
    unsigned int noise = 0x12345678u;
    for (int index = 0; index < consonantLength; ++index)
    {
        noise = noise * 1664525u + 1013904223u;
        const float random = (float) ((noise >> 8) & 0xffffu) / 32768.0f - 1.0f;
        signal[(size_t) (firstLength + index)] = 0.11f * random
            * (index % 2 == 0 ? 1.0f : -1.0f);
    }
    phase = 0.0;
    for (int index = 0; index < secondLength; ++index)
    {
        phase += 2.0 * M_PI * 246.9416506 / sampleRate;
        signal[(size_t) (firstLength + consonantLength + index)] =
            0.23f * (float) std::sin (phase) + 0.05f * (float) std::sin (3.0 * phase);
    }

    dsp::vocal::Options options;
    options.minHz = 100.0f;
    options.maxHz = 500.0f;
    options.clarityThreshold = 0.64f;
    options.noteSplitSemitones = 0.65f;
    const auto analysis = dsp::vocal::analyse (
        signal.data(), (int) signal.size(), sampleRate, options);

    REQUIRE (analysis.notes.size() == 2);
    CHECK (analysis.notes[0].centerMidi == Approx (57.0).margin (0.18));
    CHECK (analysis.notes[1].centerMidi == Approx (59.0).margin (0.18));
    CHECK (analysis.notes[0].confidence > 0.75f);
    CHECK (analysis.notes[1].confidence > 0.75f);
    CHECK (analysis.notes[0].curve.size() > 20);
    CHECK (analysis.notes[1].curve.size() > 20);
    CHECK (std::any_of (analysis.unpitched.begin(), analysis.unpitched.end(),
        [] (const auto& span) { return span.kind == dsp::vocal::FrameKind::sibilant; }));
    CHECK (analysis.suitability.level == dsp::vocal::SuitabilityLevel::suitable);
    CHECK (analysis.suitability.permitsAutomaticEditing());
}

TEST_CASE ("Vocal suitability flags competing simultaneous pitches",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int sampleCount = 96000;
    std::vector<float> monophonic ((size_t) sampleCount);
    std::vector<float> doubled ((size_t) sampleCount);
    for (int sample = 0; sample < sampleCount; ++sample)
    {
        const double first = 2.0 * M_PI * 220.0 * sample / sampleRate;
        const double second = 2.0 * M_PI * 277.182631 * sample / sampleRate;
        monophonic[(size_t) sample] = 0.22f * (float) std::sin (first)
            + 0.05f * (float) std::sin (2.0 * first);
        doubled[(size_t) sample] = 0.16f * (float) std::sin (first)
            + 0.16f * (float) std::sin (second);
    }
    dsp::vocal::Options options;
    options.minHz = 80.0f;
    options.maxHz = 600.0f;
    const auto single = dsp::vocal::analyse (
        monophonic.data(), sampleCount, sampleRate, options);
    const auto layered = dsp::vocal::analyse (
        doubled.data(), sampleCount, sampleRate, options);

    CHECK (single.suitability.level == dsp::vocal::SuitabilityLevel::suitable);
    CHECK (single.suitability.ambiguousFrameRatio < 0.06f);
    CHECK_FALSE (layered.suitability.permitsAutomaticEditing());
    CHECK ((layered.suitability.issues
            & dsp::vocal::competingPitchCandidates) != 0u);
    CHECK (layered.suitability.ambiguousFrameRatio >= 0.20f);
}

TEST_CASE ("Vocal note edits retain or suppress drift and modulation independently",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Note note;
    note.startSeconds = 1.0;
    note.endSeconds = 2.0;
    note.centerMidi = 60.0f;
    note.curve = { { 1.0, 59.8f, 0.9f }, { 1.25, 60.3f, 0.9f },
                   { 1.5, 60.0f, 0.9f }, { 1.75, 60.7f, 0.9f },
                   { 2.0, 60.4f, 0.9f } };

    dsp::vocal::NoteEdit natural;
    natural.useTarget = true;
    natural.targetMidi = 62.0f;
    CHECK (dsp::vocal::editedPitchAt (note, 1.25, natural)
           == Approx (62.3).margin (0.08));

    auto flat = natural;
    flat.drift = 0.0f;
    flat.modulation = 0.0f;
    CHECK (dsp::vocal::editedPitchAt (note, 1.1, flat) == Approx (62.0).margin (0.001));
    CHECK (dsp::vocal::editedPitchAt (note, 1.9, flat) == Approx (62.0).margin (0.001));

    auto detailOnly = natural;
    detailOnly.drift = 0.0f;
    detailOnly.modulation = 1.0f;
    CHECK (dsp::vocal::editedPitchAt (note, 1.25, detailOnly) > 62.2f);
    CHECK (dsp::vocal::sourcePitchAt (note, 1.625) == Approx (60.35).margin (0.001));
}

TEST_CASE ("Vocal modulation profile distinguishes periodic vibrato from irregular movement",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Note vibrato;
    vibrato.startSeconds = 0.0;
    vibrato.endSeconds = 0.8;
    vibrato.centerMidi = 60.0f;
    for (int index = 0; index <= 80; ++index)
    {
        const double seconds = index * 0.01;
        vibrato.curve.push_back ({ seconds,
            60.0f + 0.85f * (float) std::sin (
                2.0 * M_PI * 5.5 * seconds), 0.95f });
    }
    const auto periodic = dsp::vocal::pitchModulationProfile (vibrato);
    CHECK (periodic.residualRmsSemitones > 0.55f);
    CHECK (periodic.periodicity > 0.8f);
    CHECK (periodic.rateHz == Approx (5.5f).margin (0.4f));
    CHECK (periodic.isVibratoLike());

    auto irregular = vibrato;
    for (size_t index = 0; index < irregular.curve.size(); ++index)
        irregular.curve[index].midi = 60.0f
            + (float) ((int) ((index * 37) % 17) - 8) * 0.06f;
    const auto nonPeriodic = dsp::vocal::pitchModulationProfile (irregular);
    CHECK_FALSE (nonPeriodic.isVibratoLike());

    auto shortPeriodic = vibrato;
    shortPeriodic.endSeconds = 0.2;
    shortPeriodic.curve.resize (21);
    const auto tooShort = dsp::vocal::pitchModulationProfile (shortPeriodic);
    CHECK_FALSE (tooShort.isVibratoLike());
}

TEST_CASE ("Vocal octave stabilisation repairs short folds but keeps real octave notes",
           "[dsp][vocal-pitch]")
{
    std::vector<dsp::vocal::PitchFrame> folded (72);
    for (size_t index = 0; index < folded.size(); ++index)
    {
        auto& frame = folded[index];
        frame.kind = dsp::vocal::FrameKind::voiced;
        frame.midi = index >= 30 && index < 42 ? 48.0f : 60.0f;
        frame.hz = 440.0f * std::pow (2.0f, (frame.midi - 69.0f) / 12.0f);
    }
    dsp::vocal::stabiliseShortOctaveErrors (folded);
    CHECK (std::all_of (folded.begin(), folded.end(), [] (const auto& frame)
    {
        return std::abs (frame.midi - 60.0f) < 0.001f;
    }));
    CHECK (folded[35].hz == Approx (261.6256f).margin (0.01f));

    std::vector<dsp::vocal::PitchFrame> realOctave (70);
    for (size_t index = 0; index < realOctave.size(); ++index)
    {
        auto& frame = realOctave[index];
        frame.kind = dsp::vocal::FrameKind::voiced;
        frame.midi = index < 30 ? 60.0f : 72.0f;
        frame.hz = 440.0f * std::pow (2.0f, (frame.midi - 69.0f) / 12.0f);
    }
    dsp::vocal::stabiliseShortOctaveErrors (realOctave);
    CHECK (realOctave[20].midi == Approx (60.0f));
    CHECK (realOctave[50].midi == Approx (72.0f));
}

TEST_CASE ("Vocal segmentation rejects vibrato excursions but retains sustained steps",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int noteSamples = 48000;
    std::vector<float> signal ((size_t) noteSamples * 2);
    double phase = 0.0;
    for (int sample = 0; sample < (int) signal.size(); ++sample)
    {
        const double baseMidi = sample < noteSamples ? 60.0 : 64.0;
        const double vibrato = 1.05 * std::sin (2.0 * M_PI * 5.2
                                               * sample / sampleRate);
        const double hz = 440.0 * std::pow (2.0, (baseMidi + vibrato - 69.0) / 12.0);
        phase += 2.0 * M_PI * hz / sampleRate;
        signal[(size_t) sample] = 0.22f * (float) std::sin (phase)
            + 0.055f * (float) std::sin (2.0 * phase);
    }
    dsp::vocal::Options options;
    options.minHz = 100.0f;
    options.maxHz = 700.0f;
    options.noteSplitSemitones = 0.75f;
    options.noteSplitPersistenceSeconds = 0.065;
    const auto analysis = dsp::vocal::analyse (
        signal.data(), (int) signal.size(), sampleRate, options);
    REQUIRE (analysis.notes.size() == 2);
    CHECK (analysis.notes[0].centerMidi == Approx (60.0f).margin (0.2f));
    CHECK (analysis.notes[1].centerMidi == Approx (64.0f).margin (0.2f));
    CHECK (analysis.notes[0].endSeconds == Approx (1.0).margin (0.08));
    CHECK (analysis.notes[1].startSeconds == Approx (1.0).margin (0.08));
}

TEST_CASE ("Vocal segmentation finds a new stable note after a gradual transition",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int firstNoteSamples = 38400;
    constexpr int transitionSamples = 3840;
    constexpr int secondNoteSamples = 38400;
    std::vector<float> signal ((size_t) (firstNoteSamples + transitionSamples
                                         + secondNoteSamples));
    double phase = 0.0;
    for (int sample = 0; sample < (int) signal.size(); ++sample)
    {
        double midi = 60.0;
        if (sample >= firstNoteSamples + transitionSamples)
            midi = 64.0;
        else if (sample >= firstNoteSamples)
            midi += 4.0 * (sample - firstNoteSamples) / transitionSamples;
        const double hz = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
        phase += 2.0 * M_PI * hz / sampleRate;
        signal[(size_t) sample] = 0.22f * (float) std::sin (phase)
            + 0.05f * (float) std::sin (2.0 * phase);
    }

    dsp::vocal::Options options;
    options.minHz = 100.0f;
    options.maxHz = 700.0f;
    const auto analysis = dsp::vocal::analyse (
        signal.data(), (int) signal.size(), sampleRate, options);

    REQUIRE (analysis.notes.size() == 2);
    CHECK (analysis.notes[0].centerMidi == Approx (60.0f).margin (0.2f));
    CHECK (analysis.notes[1].centerMidi == Approx (64.0f).margin (0.2f));
    CHECK (analysis.notes[0].endSeconds == Approx (0.88).margin (0.10));
    CHECK (analysis.notes[1].startSeconds == Approx (0.88).margin (0.10));
}

TEST_CASE ("Vocal correction envelope is exact length, deterministic and consonant safe",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int sampleCount = 38400;
    juce::AudioBuffer<float> input (1, sampleCount);
    auto* source = input.getWritePointer (0);
    for (int sample = 0; sample < sampleCount; ++sample)
    {
        const double phase = 2.0 * M_PI * 220.0 * sample / sampleRate;
        source[sample] = 0.22f * (float) std::sin (phase)
            + 0.045f * (float) std::sin (2.0 * phase);
    }

    const std::vector<dsp::vocal::CorrectionPoint> envelope {
        { 0.0, 2.0f, 0.0f }, { 0.8, 2.0f, 0.0f }
    };
    const std::vector<dsp::vocal::ProtectedSpan> protectedSpans {
        { 0.30, 0.42 }
    };
    const auto first = dsp::vocal::renderPitchEnvelope (
        input, sampleRate, envelope, protectedSpans);
    const auto second = dsp::vocal::renderPitchEnvelope (
        input, sampleRate, envelope, protectedSpans);

    REQUIRE (first.getNumChannels() == 1);
    REQUIRE (first.getNumSamples() == sampleCount);
    REQUIRE (second.getNumSamples() == sampleCount);
    std::vector<float> rendered (first.getReadPointer (0),
                                 first.getReadPointer (0) + sampleCount);
    REQUIRE (allFinite (rendered));
    float deterministicDifference = 0.0f;
    for (int sample = 0; sample < sampleCount; ++sample)
        deterministicDifference = std::max (deterministicDifference,
            std::abs (first.getSample (0, sample) - second.getSample (0, sample)));
    CHECK (deterministicDifference < 1.0e-6f);

    // The protected core is sample-identical dry audio. Crossfades live outside
    // this interval and prevent a hard spectral switch at its boundaries.
    const int protectedStart = (int) (0.315 * sampleRate);
    const int protectedEnd = (int) (0.405 * sampleRate);
    CHECK (std::equal (first.getReadPointer (0) + protectedStart,
                       first.getReadPointer (0) + protectedEnd,
                       input.getReadPointer (0) + protectedStart));

    std::vector<float> pitched (
        first.getReadPointer (0) + (int) (0.56 * sampleRate),
        first.getReadPointer (0) + (int) (0.74 * sampleRate));
    CHECK (freqByZeroCross (pitched, sampleRate)
           == Approx (246.94165).margin (7.0));
    CHECK (std::abs (first.getSample (0, (int) (0.292 * sampleRate))
                    - first.getSample (0, (int) (0.292 * sampleRate) - 1)) < 0.35f);
    CHECK (std::abs (first.getSample (0, (int) (0.428 * sampleRate))
                    - first.getSample (0, (int) (0.428 * sampleRate) - 1)) < 0.35f);

    const auto rejectedPointGeometry = dsp::vocal::renderPitchEnvelope (
        input, sampleRate,
        { { 0.0, 2.0f, 0.0f },
          { 0.8, std::numeric_limits<float>::quiet_NaN(), 0.0f } });
    REQUIRE (rejectedPointGeometry.getNumSamples() == sampleCount);
    CHECK (rejectedPointGeometry.getMagnitude (
               0, 0, rejectedPointGeometry.getNumSamples()) <= 0.0f);

    const auto rejectedSpanGeometry = dsp::vocal::renderPitchEnvelope (
        input, sampleRate, envelope,
        { { 0.30, 0.42 }, { 0.40, 0.50 } });
    REQUIRE (rejectedSpanGeometry.getNumSamples() == sampleCount);
    CHECK (rejectedSpanGeometry.getMagnitude (
               0, 0, rejectedSpanGeometry.getNumSamples()) <= 0.0f);

    const auto formantShifted = dsp::vocal::renderPitchEnvelope (input, sampleRate,
        { { 0.0, 2.0f, 3.0f }, { 0.8, 2.0f, 3.0f } });
    REQUIRE (formantShifted.getNumSamples() == sampleCount);
    double formantDifference = 0.0;
    const int compareStart = (int) (0.52 * sampleRate);
    const int compareEnd = (int) (0.72 * sampleRate);
    for (int sample = compareStart; sample < compareEnd; ++sample)
        formantDifference += std::abs (formantShifted.getSample (0, sample)
                                      - first.getSample (0, sample));
    CHECK (formantDifference / (compareEnd - compareStart) > 1.0e-4);
}

TEST_CASE ("Zero vocal correction is a bit-exact bypass", "[dsp][vocal-pitch]")
{
    juce::AudioBuffer<float> input (2, 4096);
    for (int channel = 0; channel < input.getNumChannels(); ++channel)
        for (int sample = 0; sample < input.getNumSamples(); ++sample)
            input.setSample (channel, sample,
                (float) std::sin ((sample + channel * 0.25) * 0.031));
    const auto output = dsp::vocal::renderPitchEnvelope (
        input, 48000.0, { { 0.0, 0.0f, 0.0f } });
    REQUIRE (output.getNumSamples() == input.getNumSamples());
    for (int channel = 0; channel < input.getNumChannels(); ++channel)
        CHECK (std::equal (output.getReadPointer (channel),
                           output.getReadPointer (channel) + output.getNumSamples(),
                           input.getReadPointer (channel)));
}

TEST_CASE ("Vocal note edits build one safe deterministic render plan",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 7;
    note.startSeconds = 0.20;
    note.endSeconds = 0.80;
    note.centerMidi = 60.0f;
    note.curve = { { 0.20, 60.0f, 0.9f }, { 0.50, 60.0f, 0.9f },
                   { 0.80, 60.0f, 0.9f } };
    analysis.notes.push_back (note);
    analysis.unpitched.push_back ({ 0.36, 0.40, dsp::vocal::FrameKind::sibilant });

    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 7;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.formantSemitones = 1.5f;
    edit.gainDb = 3.0f;
    edit.transition = 1.0f;
    auto duplicate = edit;
    duplicate.targetMidi = 63.0f; // last edit for a stable ID wins
    auto unknown = edit;
    unknown.noteId = 999;

    const auto plan = dsp::vocal::buildRenderPlan (
        analysis, { edit, duplicate, unknown }, 1.0);
    CHECK (plan.canRender());
    CHECK_FALSE (plan.sourceSafetyWarning);
    CHECK (plan.matchedEdits == 1);
    CHECK (plan.ignoredEdits == 1);
    CHECK (plan.duplicateEdits == 1);
    REQUIRE (plan.protectedSpans.size() == 1);
    CHECK (plan.protectedSpans.front().startSeconds == Approx (0.36));
    REQUIRE (plan.correctionPoints.size() >= 5);
    const auto middle = std::min_element (plan.correctionPoints.begin(),
        plan.correctionPoints.end(), [] (const auto& left, const auto& right)
        {
            return std::abs (left.seconds - 0.50) < std::abs (right.seconds - 0.50);
        });
    REQUIRE (middle != plan.correctionPoints.end());
    CHECK (middle->pitchSemitones == Approx (3.0f).margin (0.001f));
    CHECK (middle->formantSemitones == Approx (1.5f).margin (0.001f));
    CHECK (middle->gainDb == Approx (3.0f).margin (0.001f));

    auto malformedEdit = edit;
    malformedEdit.targetMidi = std::numeric_limits<float>::quiet_NaN();
    const auto malformedEditPlan = dsp::vocal::buildRenderPlan (
        analysis, { malformedEdit }, 1.0);
    CHECK (malformedEditPlan.invalidEdits);
    CHECK_FALSE (malformedEditPlan.canRender());
    CHECK (malformedEditPlan.correctionPoints.empty());

    auto duplicateAnalysis = analysis;
    duplicateAnalysis.notes.push_back (note);
    const auto duplicateAnalysisPlan = dsp::vocal::buildRenderPlan (
        duplicateAnalysis, { edit }, 1.0);
    CHECK (duplicateAnalysisPlan.invalidAnalysis);
    CHECK_FALSE (duplicateAnalysisPlan.canRender());
    CHECK (duplicateAnalysisPlan.correctionPoints.empty());

    auto adjacentAnalysis = analysis;
    adjacentAnalysis.notes.front().endSeconds = 0.50;
    adjacentAnalysis.notes.front().curve = {
        { 0.20, 60.0f, 0.9f }, { 0.50, 60.0f, 0.9f }
    };
    auto adjacentNote = note;
    adjacentNote.id = 8;
    adjacentNote.startSeconds = std::nextafter (0.50, 0.0);
    adjacentNote.endSeconds = 0.80;
    adjacentNote.curve = { { adjacentNote.startSeconds, 62.0f, 0.9f },
                           { adjacentNote.endSeconds, 62.0f, 0.9f } };
    adjacentAnalysis.notes.push_back (adjacentNote);
    const auto adjacentAnalysisPlan = dsp::vocal::buildRenderPlan (
        adjacentAnalysis, { edit }, 1.0);
    CHECK_FALSE (adjacentAnalysisPlan.invalidAnalysis);
    CHECK (adjacentAnalysisPlan.canRender());

    adjacentAnalysis.notes.back().startSeconds = 0.49;
    adjacentAnalysis.notes.back().curve.front().seconds = 0.49;
    const auto overlappingAnalysisPlan = dsp::vocal::buildRenderPlan (
        adjacentAnalysis, { edit }, 1.0);
    CHECK (overlappingAnalysisPlan.invalidAnalysis);
    CHECK_FALSE (overlappingAnalysisPlan.canRender());
    CHECK (overlappingAnalysisPlan.correctionPoints.empty());

    const auto start = std::min_element (plan.correctionPoints.begin(),
        plan.correctionPoints.end(), [] (const auto& left, const auto& right)
        {
            return std::abs (left.seconds - 0.20) < std::abs (right.seconds - 0.20);
        });
    REQUIRE (start != plan.correctionPoints.end());
    CHECK (start->pitchSemitones == Approx (0.0f).margin (0.0001f));
    CHECK (start->gainDb == Approx (0.0f).margin (0.0001f));
    const auto repeated = dsp::vocal::buildRenderPlan (
        analysis, { edit, duplicate, unknown }, 1.0);
    REQUIRE (repeated.correctionPoints.size() == plan.correctionPoints.size());
    for (size_t index = 0; index < plan.correctionPoints.size(); ++index)
    {
        CHECK (repeated.correctionPoints[index].seconds
               == Approx (plan.correctionPoints[index].seconds).margin (0.0));
        CHECK (repeated.correctionPoints[index].pitchSemitones
               == Approx (plan.correctionPoints[index].pitchSemitones).margin (0.0));
        CHECK (repeated.correctionPoints[index].formantSemitones
               == Approx (plan.correctionPoints[index].formantSemitones).margin (0.0));
        CHECK (repeated.correctionPoints[index].gainDb
               == Approx (plan.correctionPoints[index].gainDb).margin (0.0));
    }
}

TEST_CASE ("Adjacent inherited vocal edits remain seamless across a note split",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note left;
    left.id = 1;
    left.startSeconds = 0.20;
    left.endSeconds = 0.50;
    left.centerMidi = 60.0f;
    left.curve = { { 0.20, 60.0f, 1.0f }, { 0.50, 60.0f, 1.0f } };
    auto right = left;
    right.id = 3;
    right.startSeconds = 0.50;
    right.endSeconds = 0.80;
    right.curve = { { 0.50, 60.0f, 1.0f }, { 0.80, 60.0f, 1.0f } };
    analysis.notes = { left, right };

    dsp::vocal::NoteRenderEdit leftEdit;
    leftEdit.noteId = 1;
    leftEdit.useTarget = true;
    leftEdit.targetMidi = 62.0f;
    leftEdit.formantSemitones = 1.0f;
    leftEdit.gainDb = 2.0f;
    leftEdit.transition = 1.0f;
    auto rightEdit = leftEdit;
    rightEdit.noteId = 3;

    const auto continuous = dsp::vocal::buildRenderPlan (
        analysis, { leftEdit, rightEdit }, 1.0);
    REQUIRE (continuous.canRender());
    const auto boundary = std::find_if (continuous.correctionPoints.begin(),
        continuous.correctionPoints.end(), [] (const auto& point)
        {
            return std::abs (point.seconds - 0.50) < 1.0e-9;
        });
    REQUIRE (boundary != continuous.correctionPoints.end());
    CHECK (boundary->pitchSemitones == Approx (2.0f).margin (1.0e-4));
    CHECK (boundary->formantSemitones == Approx (1.0f).margin (1.0e-4));
    CHECK (boundary->gainDb == Approx (2.0f).margin (1.0e-4));

    const auto outerStart = std::find_if (continuous.correctionPoints.begin(),
        continuous.correctionPoints.end(), [] (const auto& point)
        {
            return std::abs (point.seconds - 0.20) < 1.0e-9;
        });
    const auto outerEnd = std::find_if (continuous.correctionPoints.begin(),
        continuous.correctionPoints.end(), [] (const auto& point)
        {
            return std::abs (point.seconds - 0.80) < 1.0e-9;
        });
    REQUIRE (outerStart != continuous.correctionPoints.end());
    REQUIRE (outerEnd != continuous.correctionPoints.end());
    CHECK (outerStart->pitchSemitones == Approx (0.0f).margin (1.0e-6));
    CHECK (outerEnd->pitchSemitones == Approx (0.0f).margin (1.0e-6));

    rightEdit.targetMidi = 64.0f;
    const auto conflicting = dsp::vocal::buildRenderPlan (
        analysis, { leftEdit, rightEdit }, 1.0);
    const auto protectedBoundary = std::find_if (conflicting.correctionPoints.begin(),
        conflicting.correctionPoints.end(), [] (const auto& point)
        {
            return std::abs (point.seconds - 0.50) < 1.0e-9;
        });
    REQUIRE (protectedBoundary != conflicting.correctionPoints.end());
    CHECK (protectedBoundary->pitchSemitones == Approx (0.0f).margin (1.0e-6));
}

TEST_CASE ("Vocal plan blocks unsafe automatic and conflicting timing edits",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::review;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.0;
    note.endSeconds = 0.10;
    note.centerMidi = 60.0f;
    note.curve = { { 0.0, 60.0f, 1.0f }, { 0.10, 60.0f, 1.0f } };
    analysis.notes.push_back (note);
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 61.0f;

    const auto automatic = dsp::vocal::buildRenderPlan (analysis, { edit }, 0.10);
    CHECK (automatic.sourceSafetyWarning);
    CHECK (automatic.automaticEditingBlocked);
    CHECK_FALSE (automatic.canRender());

    dsp::vocal::RenderPlanOptions manual;
    manual.automaticEditing = false;
    const auto manualPlan = dsp::vocal::buildRenderPlan (analysis, { edit }, 0.10, manual);
    CHECK (manualPlan.sourceSafetyWarning);
    CHECK_FALSE (manualPlan.automaticEditingBlocked);
    CHECK (manualPlan.canRender());

    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.sampleRate = 48000.0;
    edit.timingScale = 1.1f;
    const auto timing = dsp::vocal::buildRenderPlan (analysis, { edit }, 0.10);
    CHECK (timing.hasTimingEdits);
    CHECK (timing.invalidTimingMap);
    CHECK_FALSE (timing.canRender());

    dsp::vocal::RenderPlanOptions malformedPlanOptions;
    malformedPlanOptions.minimumTransitionMs =
        std::numeric_limits<double>::quiet_NaN();
    const auto malformedPlan = dsp::vocal::buildRenderPlan (
        analysis, { edit }, 0.10, malformedPlanOptions);
    CHECK (malformedPlan.invalidOptions);
    CHECK_FALSE (malformedPlan.canRender());
    CHECK (malformedPlan.correctionPoints.empty());

    juce::AudioBuffer<float> input (1, 4800);
    for (int sample = 0; sample < input.getNumSamples(); ++sample)
        input.setSample (0, sample, (float) sample / 4800.0f);
    const auto blocked = dsp::vocal::renderNoteEdits (
        input, 48000.0, analysis, { edit });
    CHECK_FALSE (blocked.rendered);
    CHECK (blocked.plan.invalidTimingMap);
    CHECK (std::equal (blocked.audio.getReadPointer (0),
                       blocked.audio.getReadPointer (0) + blocked.audio.getNumSamples(),
                       input.getReadPointer (0)));

    const auto rejectedPlanOptions = dsp::vocal::renderNoteEdits (
        input, 48000.0, analysis, { edit }, malformedPlanOptions);
    CHECK_FALSE (rejectedPlanOptions.rendered);
    CHECK (rejectedPlanOptions.plan.invalidOptions);
    CHECK (std::equal (
        rejectedPlanOptions.audio.getReadPointer (0),
        rejectedPlanOptions.audio.getReadPointer (0)
            + rejectedPlanOptions.audio.getNumSamples(),
        input.getReadPointer (0)));

    auto malformedEdit = edit;
    malformedEdit.timingScale = std::numeric_limits<float>::infinity();
    const auto rejectedEdit = dsp::vocal::renderNoteEdits (
        input, 48000.0, analysis, { malformedEdit });
    CHECK_FALSE (rejectedEdit.rendered);
    CHECK (rejectedEdit.plan.invalidEdits);
    CHECK (std::equal (
        rejectedEdit.audio.getReadPointer (0),
        rejectedEdit.audio.getReadPointer (0)
            + rejectedEdit.audio.getNumSamples(),
        input.getReadPointer (0)));

    auto malformedAnalysis = analysis;
    malformedAnalysis.notes.front().curve.front().midi =
        std::numeric_limits<float>::quiet_NaN();
    const auto rejectedAnalysis = dsp::vocal::renderNoteEdits (
        input, 48000.0, malformedAnalysis, { edit });
    CHECK_FALSE (rejectedAnalysis.rendered);
    CHECK (rejectedAnalysis.plan.invalidAnalysis);
    CHECK (std::equal (
        rejectedAnalysis.audio.getReadPointer (0),
        rejectedAnalysis.audio.getReadPointer (0)
            + rejectedAnalysis.audio.getNumSamples(),
        input.getReadPointer (0)));
}

TEST_CASE ("Vocal timing map is exact deterministic and restores consonants",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int sampleCount = 48000;
    juce::AudioBuffer<float> input (1, sampleCount);
    for (int sample = 0; sample < sampleCount; ++sample)
    {
        const double phase = 2.0 * M_PI * 220.0 * sample / sampleRate;
        input.setSample (0, sample, 0.16f * (float) std::sin (phase));
    }
    for (int sample = (int) (0.30 * sampleRate);
         sample < (int) (0.35 * sampleRate); ++sample)
        input.setSample (0, sample, ((sample * 37) % 101) / 250.0f - 0.2f);

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = sampleRate;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 12;
    note.startSeconds = 0.20;
    note.endSeconds = 0.60;
    note.centerMidi = 57.0f;
    note.curve = { { 0.20, 57.0f, 0.9f }, { 0.40, 57.0f, 0.9f },
                   { 0.60, 57.0f, 0.9f } };
    analysis.notes.push_back (note);
    analysis.unpitched.push_back ({ 0.30, 0.35, dsp::vocal::FrameKind::sibilant });
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 12;
    edit.timingOffsetSeconds = 0.05;
    edit.timingScale = 1.25f;

    const auto plan = dsp::vocal::buildRenderPlan (analysis, { edit }, 1.0);
    REQUIRE (plan.canRender());
    CHECK (plan.hasTimingEdits);
    CHECK_FALSE (plan.invalidTimingMap);
    REQUIRE (plan.timeAnchors.size() >= 6);
    const auto noteStart = std::find_if (plan.timeAnchors.begin(), plan.timeAnchors.end(),
        [] (const auto& anchor) { return std::abs (anchor.sourceSeconds - 0.20) < 1.0e-8; });
    const auto noteEnd = std::find_if (plan.timeAnchors.begin(), plan.timeAnchors.end(),
        [] (const auto& anchor) { return std::abs (anchor.sourceSeconds - 0.60) < 1.0e-8; });
    REQUIRE (noteStart != plan.timeAnchors.end());
    REQUIRE (noteEnd != plan.timeAnchors.end());
    CHECK (noteStart->outputSeconds == Approx (0.25).margin (1.0e-8));
    CHECK (noteEnd->outputSeconds == Approx (0.75).margin (1.0e-8));
    REQUIRE (plan.protectedTimeSpans.size() == 1);
    const auto& protectedSpan = plan.protectedTimeSpans.front();
    CHECK (protectedSpan.outputEndSeconds - protectedSpan.outputStartSeconds
           == Approx (0.05).margin (1.0e-8));

    const auto first = dsp::vocal::renderNoteEdits (input, sampleRate, analysis, { edit });
    const auto second = dsp::vocal::renderNoteEdits (input, sampleRate, analysis, { edit });
    REQUIRE (first.rendered);
    REQUIRE (second.rendered);
    REQUIRE_FALSE (first.timingRenderFailed);
    REQUIRE (first.audio.getNumSamples() == sampleCount);
    float repeatDifference = 0.0f;
    for (int sample = 0; sample < sampleCount; ++sample)
        repeatDifference = std::max (repeatDifference,
            std::abs (first.audio.getSample (0, sample) - second.audio.getSample (0, sample)));
    CHECK (repeatDifference < 1.0e-7f);

    const int sourceCore = (int) std::lround (0.31 * sampleRate);
    const int outputCore = (int) std::lround (
        (protectedSpan.outputStartSeconds + 0.01) * sampleRate);
    const int coreSamples = (int) std::lround (0.03 * sampleRate);
    CHECK (std::equal (first.audio.getReadPointer (0) + outputCore,
                       first.audio.getReadPointer (0) + outputCore + coreSamples,
                       input.getReadPointer (0) + sourceCore));
}

TEST_CASE ("Vocal note render returns to exact dry audio outside edited notes",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int sampleCount = 48000;
    juce::AudioBuffer<float> input (1, sampleCount);
    for (int sample = 0; sample < sampleCount; ++sample)
        input.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * M_PI * 220.0 * sample / sampleRate));

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = sampleRate;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 18;
    note.startSeconds = 0.20;
    note.endSeconds = 0.60;
    note.centerMidi = 57.0f;
    note.curve = { { 0.20, 57.0f, 0.95f },
                   { 0.40, 57.0f, 0.95f },
                   { 0.60, 57.0f, 0.95f } };
    analysis.notes.push_back (note);

    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = note.id;
    edit.useTarget = true;
    edit.targetMidi = 60.0f;
    edit.pitchCenter = 1.0f;
    edit.drift = 0.25f;
    edit.modulation = 0.35f;
    const auto rendered = dsp::vocal::renderNoteEdits (
        input, sampleRate, analysis, { edit });
    REQUIRE (rendered.rendered);

    const int noteStart = (int) std::lround (note.startSeconds * sampleRate);
    const int noteEnd = (int) std::lround (note.endSeconds * sampleRate);
    CHECK (std::equal (rendered.audio.getReadPointer (0),
                       rendered.audio.getReadPointer (0) + noteStart,
                       input.getReadPointer (0)));
    CHECK (std::equal (rendered.audio.getReadPointer (0) + noteEnd,
                       rendered.audio.getReadPointer (0) + sampleCount,
                       input.getReadPointer (0) + noteEnd));
    float editedDifference = 0.0f;
    for (int sample = noteStart; sample < noteEnd; ++sample)
        editedDifference = std::max (editedDifference, std::abs (
            rendered.audio.getSample (0, sample) - input.getSample (0, sample)));
    CHECK (editedDifference > 0.01f);
}

TEST_CASE ("Vocal gain envelope processes every channel without pitch backend",
           "[dsp][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> input (3, 4800);
    for (int channel = 0; channel < input.getNumChannels(); ++channel)
        input.clear (channel, 0, input.getNumSamples());
    for (int channel = 0; channel < input.getNumChannels(); ++channel)
        for (int sample = 0; sample < input.getNumSamples(); ++sample)
            input.setSample (channel, sample, 0.1f * (float) (channel + 1));
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = sampleRate;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 3;
    note.startSeconds = 0.0;
    note.endSeconds = 0.10;
    note.centerMidi = 60.0f;
    note.curve = { { 0.0, 60.0f, 1.0f }, { 0.10, 60.0f, 1.0f } };
    analysis.notes.push_back (note);
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 3;
    edit.gainDb = 6.0f;
    const auto rendered = dsp::vocal::renderNoteEdits (
        input, sampleRate, analysis, { edit });
    REQUIRE (rendered.rendered);
    const auto& output = rendered.audio;
    const float gain = std::pow (10.0f, 6.0f / 20.0f);
    REQUIRE (output.getNumChannels() == 3);
    for (int channel = 0; channel < output.getNumChannels(); ++channel)
        CHECK (output.getSample (channel, 2400)
               == Approx (0.1f * (float) (channel + 1) * gain).margin (1.0e-6f));

    analysis.sampleRate = std::nextafter (
        sampleRate, std::numeric_limits<double>::infinity());
    const auto nearRateMismatch = dsp::vocal::renderNoteEdits (
        input, sampleRate, analysis, { edit });
    CHECK_FALSE (nearRateMismatch.rendered);
    CHECK (nearRateMismatch.plan.invalidAnalysis);
    CHECK (std::equal (
        nearRateMismatch.audio.getReadPointer (2),
        nearRateMismatch.audio.getReadPointer (2)
            + nearRateMismatch.audio.getNumSamples(),
        input.getReadPointer (2)));

    analysis.sampleRate = 44100.0;
    const auto mismatched = dsp::vocal::renderNoteEdits (
        input, sampleRate, analysis, { edit });
    CHECK_FALSE (mismatched.rendered);
    CHECK (mismatched.plan.invalidAnalysis);
    CHECK (std::equal (mismatched.audio.getReadPointer (2),
                       mismatched.audio.getReadPointer (2) + mismatched.audio.getNumSamples(),
                       input.getReadPointer (2)));

    analysis.sampleRate = 1000000.0;
    const auto unsupportedRate = dsp::vocal::renderNoteEdits (
        input, analysis.sampleRate, analysis, { edit });
    CHECK_FALSE (unsupportedRate.rendered);
    CHECK (unsupportedRate.plan.invalidAnalysis);
    CHECK (std::equal (
        unsupportedRate.audio.getReadPointer (2),
        unsupportedRate.audio.getReadPointer (2)
            + unsupportedRate.audio.getNumSamples(),
        input.getReadPointer (2)));

    const auto rejectedEnvelope = dsp::vocal::renderPitchEnvelope (
        input, analysis.sampleRate,
        { { 0.0, 0.0f, 0.0f, 6.0f },
          { 0.10, 0.0f, 0.0f, 6.0f } });
    REQUIRE (rejectedEnvelope.getNumChannels() == input.getNumChannels());
    REQUIRE (rejectedEnvelope.getNumSamples() == input.getNumSamples());
    for (int channel = 0; channel < rejectedEnvelope.getNumChannels(); ++channel)
        CHECK (rejectedEnvelope.getMagnitude (
                   channel, 0, rejectedEnvelope.getNumSamples()) <= 0.0f);

    analysis.sampleRate = sampleRate;
    juce::AudioBuffer<float> nonFiniteInput;
    nonFiniteInput.makeCopyOf (input);
    nonFiniteInput.setSample (
        1, 2400, std::numeric_limits<float>::quiet_NaN());
    const auto rejectedNonFinite = dsp::vocal::renderNoteEdits (
        nonFiniteInput, sampleRate, analysis, { edit });
    CHECK_FALSE (rejectedNonFinite.rendered);
    CHECK (rejectedNonFinite.plan.invalidAnalysis);
    for (int channel = 0; channel < rejectedNonFinite.audio.getNumChannels(); ++channel)
        CHECK (rejectedNonFinite.audio.getMagnitude (
                   channel, 0, rejectedNonFinite.audio.getNumSamples()) <= 0.0f);

    juce::AudioBuffer<float> excessiveInput;
    excessiveInput.makeCopyOf (input);
    excessiveInput.setSample (
        1, 2400, dsp::vocal::maximumAnalysisSampleMagnitude + 1.0f);
    const auto rejectedExcessive = dsp::vocal::renderNoteEdits (
        excessiveInput, sampleRate, analysis, { edit });
    CHECK_FALSE (rejectedExcessive.rendered);
    CHECK (rejectedExcessive.plan.invalidAnalysis);
    for (int channel = 0; channel < rejectedExcessive.audio.getNumChannels(); ++channel)
        CHECK (rejectedExcessive.audio.getMagnitude (
                   channel, 0, rejectedExcessive.audio.getNumSamples()) <= 0.0f);

    const auto rejectedNonFiniteEnvelope = dsp::vocal::renderPitchEnvelope (
        nonFiniteInput, sampleRate,
        { { 0.0, 0.0f, 0.0f, 6.0f },
          { 0.10, 0.0f, 0.0f, 6.0f } });
    const auto rejectedExcessiveEnvelope = dsp::vocal::renderPitchEnvelope (
        excessiveInput, sampleRate,
        { { 0.0, 0.0f, 0.0f, 6.0f },
          { 0.10, 0.0f, 0.0f, 6.0f } });
    for (int channel = 0; channel < input.getNumChannels(); ++channel)
    {
        CHECK (rejectedNonFiniteEnvelope.getMagnitude (
                   channel, 0, rejectedNonFiniteEnvelope.getNumSamples()) <= 0.0f);
        CHECK (rejectedExcessiveEnvelope.getMagnitude (
                   channel, 0, rejectedExcessiveEnvelope.getNumSamples()) <= 0.0f);
    }

    juce::AudioBuffer<float> excessiveChannels (
        dsp::vocal::maximumRenderChannels + 1, 1);
    excessiveChannels.clear();
    const auto rejectedDimensions = dsp::vocal::renderNoteEdits (
        excessiveChannels, sampleRate, analysis, { edit });
    CHECK_FALSE (rejectedDimensions.rendered);
    CHECK (rejectedDimensions.plan.invalidAnalysis);
    CHECK (rejectedDimensions.audio.getNumChannels() == 0);
    CHECK (rejectedDimensions.audio.getNumSamples() == 0);
    const auto rejectedDimensionEnvelope = dsp::vocal::renderPitchEnvelope (
        excessiveChannels, sampleRate,
        { { 0.0, 0.0f, 0.0f, 6.0f } });
    CHECK (rejectedDimensionEnvelope.getNumChannels() == 0);
    CHECK (rejectedDimensionEnvelope.getNumSamples() == 0);

    dsp::vocal::RenderOptions invalidRenderOptions;
    invalidRenderOptions.parameterSmoothingMs =
        std::numeric_limits<double>::quiet_NaN();
    const auto rejectedOptions = dsp::vocal::renderNoteEdits (
        input, sampleRate, analysis, { edit }, {}, invalidRenderOptions);
    CHECK_FALSE (rejectedOptions.rendered);
    CHECK (rejectedOptions.invalidRenderOptions);
    CHECK (std::equal (
        rejectedOptions.audio.getReadPointer (2),
        rejectedOptions.audio.getReadPointer (2)
            + rejectedOptions.audio.getNumSamples(),
        input.getReadPointer (2)));
    const auto rejectedOptionEnvelope = dsp::vocal::renderPitchEnvelope (
        input, sampleRate,
        { { 0.0, 0.0f, 0.0f, 6.0f } }, {}, invalidRenderOptions);
    REQUIRE (rejectedOptionEnvelope.getNumChannels()
             == input.getNumChannels());
    REQUIRE (rejectedOptionEnvelope.getNumSamples()
             == input.getNumSamples());
    for (int channel = 0; channel < rejectedOptionEnvelope.getNumChannels(); ++channel)
        CHECK (rejectedOptionEnvelope.getMagnitude (
                   channel, 0, rejectedOptionEnvelope.getNumSamples()) <= 0.0f);
}

TEST_CASE ("Cancelled vocal analysis publishes no partial cache", "[dsp][vocal-pitch]")
{
    std::vector<float> input (48000, 0.0f);
    for (int sample = 0; sample < (int) input.size(); ++sample)
        input[(size_t) sample] = 0.2f * (float) std::sin (
            2.0 * M_PI * 220.0 * sample / 48000.0);
    int checks = 0;
    const auto cancelled = dsp::vocal::analyse (
        input.data(), (int) input.size(), 48000.0, {}, [&checks]
        {
            return ++checks > 4;
        });
    CHECK (cancelled.cancelled);
    CHECK (cancelled.frames.empty());
    CHECK (cancelled.notes.empty());
    CHECK (cancelled.unpitched.empty());
}

TEST_CASE ("Direct vocal analysis rejects malformed input before publishing identity",
           "[dsp][vocal-pitch]")
{
    std::vector<float> input (2048, 0.0f);
    for (int sample = 0; sample < (int) input.size(); ++sample)
        input[(size_t) sample] = 0.2f * (float) std::sin (
            2.0 * M_PI * 220.0 * sample / 48000.0);

    auto nonFinite = input;
    nonFinite[1024] = std::numeric_limits<float>::quiet_NaN();
    const auto rejectedNonFinite = dsp::vocal::analyse (
        nonFinite.data(), (int) nonFinite.size(), 48000.0);
    CHECK (rejectedNonFinite.sampleRate <= 0.0);
    CHECK (rejectedNonFinite.frames.empty());
    CHECK (rejectedNonFinite.notes.empty());

    auto excessive = input;
    excessive[1024] = dsp::vocal::maximumAnalysisSampleMagnitude + 1.0f;
    const auto rejectedMagnitude = dsp::vocal::analyse (
        excessive.data(), (int) excessive.size(), 48000.0);
    CHECK (rejectedMagnitude.sampleRate <= 0.0);
    CHECK (rejectedMagnitude.frames.empty());

    dsp::vocal::Options invalidOptions;
    invalidOptions.clarityThreshold =
        std::numeric_limits<float>::infinity();
    const auto rejectedOptions = dsp::vocal::analyse (
        input.data(), (int) input.size(), 48000.0, invalidOptions);
    CHECK (rejectedOptions.sampleRate <= 0.0);
    CHECK (rejectedOptions.notes.empty());

    const auto rejectedRate = dsp::vocal::analyse (
        input.data(), (int) input.size(), 1000000.0);
    CHECK (rejectedRate.sampleRate <= 0.0);
    CHECK (rejectedRate.frames.empty());
}

TEST_CASE ("Vocal validation reports voicing pitch octave and boundary errors",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::ValidationReference reference;
    reference.startSeconds = 0.0;
    reference.endSeconds = 1.0;
    reference.notes = { { 0.10, 0.40, 60.0f }, { 0.60, 0.90, 64.0f } };

    dsp::vocal::Analysis analysis;
    analysis.frames = {
        { 0, 0.05, dsp::vocal::FrameKind::voiced, 0.0f, 55.0f }, // false positive
        { 0, 0.15, dsp::vocal::FrameKind::voiced, 0.0f, 60.1f },
        { 0, 0.25, dsp::vocal::FrameKind::voiced, 0.0f, 72.0f }, // octave error
        { 0, 0.35, dsp::vocal::FrameKind::unvoiced },            // false negative
        { 0, 0.50, dsp::vocal::FrameKind::unvoiced },
        { 0, 0.65, dsp::vocal::FrameKind::voiced, 0.0f, 63.8f },
        { 0, 0.75, dsp::vocal::FrameKind::voiced, 0.0f, 64.3f },
        { 0, 0.85, dsp::vocal::FrameKind::voiced, 0.0f, 64.0f },
        { 0, 0.95, dsp::vocal::FrameKind::unvoiced }
    };
    dsp::vocal::Note first, second, extra;
    first.startSeconds = 0.08; first.endSeconds = 0.43;
    second.startSeconds = 0.62; second.endSeconds = 0.88;
    extra.startSeconds = 0.93; extra.endSeconds = 0.98;
    analysis.notes = { first, second, extra };

    const auto report = dsp::vocal::validate (analysis, reference);
    REQUIRE (report.valid);
    CHECK (report.evaluatedFrames == 9);
    CHECK (report.truePositiveVoicedFrames == 5);
    CHECK (report.falsePositiveVoicedFrames == 1);
    CHECK (report.falseNegativeVoicedFrames == 1);
    CHECK (report.voicedPrecision == Approx (5.0 / 6.0));
    CHECK (report.voicedRecall == Approx (5.0 / 6.0));
    CHECK (report.voicedF1 == Approx (5.0 / 6.0));
    CHECK (report.pitchComparedFrames == 5);
    CHECK (report.medianAbsoluteCents == Approx (20.0f).margin (0.001));
    CHECK (report.p95AbsoluteCents == Approx (966.0f).margin (0.01));
    CHECK (report.octaveErrorFrames == 1);
    CHECK (report.octaveErrorRate == Approx (0.2f));
    CHECK (report.matchedNotes == 2);
    CHECK (report.missedNotes == 0);
    CHECK (report.extraNotes == 1);
    CHECK (report.medianBoundaryErrorMs == Approx (20.0f).margin (0.001));
    CHECK (report.p95BoundaryErrorMs == Approx (28.5f).margin (0.001));
}

TEST_CASE ("Vocal validation rejects ambiguous annotation timelines",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::Analysis analysis;
    analysis.frames.push_back ({ 0, 0.1, dsp::vocal::FrameKind::voiced });
    dsp::vocal::ValidationReference overlapping;
    overlapping.startSeconds = 0.0;
    overlapping.endSeconds = 1.0;
    overlapping.notes = { { 0.1, 0.6, 60.0f }, { 0.5, 0.8, 62.0f } };
    CHECK_FALSE (dsp::vocal::validate (analysis, overlapping).valid);

    analysis.cancelled = true;
    overlapping.notes = { { 0.1, 0.6, 60.0f } };
    CHECK_FALSE (dsp::vocal::validate (analysis, overlapping).valid);
}

TEST_CASE ("Vocal validation scores voiced transitions without inventing pitch truth",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::ValidationReference reference;
    reference.startSeconds = 0.0;
    reference.endSeconds = 0.5;
    reference.notes = { { 0.1, 0.2, 60.0f }, { 0.3, 0.4, 62.0f } };
    reference.voicedOnly = { { 0.2, 0.3 } };
    dsp::vocal::Analysis analysis;
    analysis.frames = {
        { 0, 0.05, dsp::vocal::FrameKind::unvoiced },
        { 0, 0.15, dsp::vocal::FrameKind::voiced, 0.0f, 60.1f },
        { 0, 0.25, dsp::vocal::FrameKind::voiced, 0.0f, 75.0f },
        { 0, 0.35, dsp::vocal::FrameKind::voiced, 0.0f, 62.2f },
        { 0, 0.45, dsp::vocal::FrameKind::unvoiced }
    };
    const auto report = dsp::vocal::validate (analysis, reference);
    REQUIRE (report.valid);
    CHECK (report.truePositiveVoicedFrames == 3);
    CHECK (report.pitchComparedFrames == 2);
    CHECK (report.medianAbsoluteCents == Approx (15.0f).margin (0.001f));
    CHECK (report.octaveErrorFrames == 0);
    CHECK (report.voicedPrecision == Approx (1.0f));
    CHECK (report.voicedRecall == Approx (1.0f));
}

TEST_CASE ("Vocal validation follows time-aligned reference pitch contours",
           "[dsp][vocal-pitch]")
{
    dsp::vocal::ValidationReference reference;
    reference.startSeconds = 0.0;
    reference.endSeconds = 0.4;
    reference.notes = { { 0.1, 0.3, 60.0f } };
    reference.pitchCurve = { { 0.1, 60.2f }, { 0.2, 60.4f }, { 0.3, 60.2f } };
    dsp::vocal::Analysis analysis;
    analysis.frames = {
        { 0, 0.15, dsp::vocal::FrameKind::voiced, 0.0f, 60.3f },
        { 0, 0.25, dsp::vocal::FrameKind::voiced, 0.0f, 60.3f }
    };
    const auto report = dsp::vocal::validate (analysis, reference);
    REQUIRE (report.valid);
    CHECK (report.pitchComparedFrames == 2);
    CHECK (report.medianAbsoluteCents == Approx (0.0f).margin (0.001f));
}

TEST_CASE ("Pitch detection finds the fundamental, not its octave")
{
    constexpr double sr = 48000.0;
    constexpr int    n  = 4096;
    std::vector<float> buf ((size_t) n);

    auto fill = [&] (double hz, double secondHarmonic)
    {
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / sr;
            buf[(size_t) i] = (float) (std::sin (2.0 * juce::MathConstants<double>::pi * hz * t)
                            + secondHarmonic * std::sin (4.0 * juce::MathConstants<double>::pi * hz * t));
        }
    };

    SECTION ("a pure tone")
    {
        fill (440.0, 0.0);
        const auto p = dsp::detectPitch (buf.data(), n, sr);
        CHECK (p.hz == Approx (440.0f).epsilon (0.005));
    }

    SECTION ("a tone whose 2nd harmonic is LOUDER than its fundamental")
    {
        // Plain autocorrelation reports 164.8 Hz here (the octave up). This is
        // the case the NSDF + first-peak rule exists for.
        fill (82.41, 1.5);
        const auto p = dsp::detectPitch (buf.data(), n, sr);
        CHECK (p.hz == Approx (82.41f).epsilon (0.01));
    }

    SECTION ("silence is not a note")
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        CHECK (dsp::detectPitch (buf.data(), n, sr).hz == 0.0f);
    }
}

TEST_CASE ("Cents deviation is measured from the nearest note")
{
    using dsp::centsOffNearest;
    CHECK (centsOffNearest (440.0) == Approx (0.0).margin (0.001));
    // A quarter-tone sharp of A4 is +50 cents; a hair flat reads negative.
    CHECK (centsOffNearest (440.0 * std::pow (2.0, 0.25 / 12.0)) == Approx (25.0).margin (0.01));
    CHECK (centsOffNearest (438.0) < 0.0);
    CHECK (dsp::midiNoteForHz (440.0) == Approx (69.0));
}

// ── Key detection ───────────────────────────────────────────────────────────
namespace
{
    // Build a few seconds of a chord progression from pure tones, so the test
    // is about the DETECTOR rather than about any particular recording.
    std::vector<float> renderProgression (const std::vector<std::vector<int>>& chords,
                                          double sr, double chordSeconds)
    {
        const int per = (int) (sr * chordSeconds);
        std::vector<float> out ((size_t) per * chords.size(), 0.0f);
        int w = 0;
        for (const auto& chord : chords)
        {
            for (int i = 0; i < per; ++i)
            {
                double v = 0.0;
                for (int note : chord)
                {
                    const double hz = 440.0 * std::pow (2.0, (note - 69) / 12.0);
                    v += 0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / sr);
                }
                out[(size_t) (w + i)] = (float) v;
            }
            w += per;
        }
        return out;
    }
}

TEST_CASE ("Key detection reads a chord progression")
{
    constexpr double sr = 44100.0;

    SECTION ("C major: I - IV - V - I")
    {
        // C E G / F A C / G B D / C E G, around middle C.
        auto buf = renderProgression ({ {60,64,67}, {65,69,72}, {67,71,74}, {60,64,67} }, sr, 1.0);
        const auto k = dsp::detectKey (buf.data(), (int) buf.size(), sr);
        REQUIRE (k.isValid());
        CHECK (dsp::keyName (k) == juce::String ("C"));
    }

    SECTION ("A minor: i - iv - v - i")
    {
        // A C E / D F A / E G B / A C E.
        auto buf = renderProgression ({ {57,60,64}, {62,65,69}, {64,67,71}, {57,60,64} }, sr, 1.0);
        const auto k = dsp::detectKey (buf.data(), (int) buf.size(), sr);
        REQUIRE (k.isValid());
        // Relative major/minor share notes, so the honest check is the pitch
        // class SET, which is what a browser label is for: Am or its relative C.
        const auto name = dsp::keyName (k);
        CHECK ((name == juce::String ("Am") || name == juce::String ("C")));
    }

    SECTION ("silence has no key")
    {
        std::vector<float> quiet (44100, 0.0f);
        CHECK_FALSE (dsp::detectKey (quiet.data(), (int) quiet.size(), sr).isValid());
    }
}

// ── Linkwitz-Riley 3-band split ─────────────────────────────────────────────
// The multiband compressor's crossover. LR4 bands sum to an ALLPASS - flat
// magnitude, shifted phase - which is the property that lets you split, process
// and recombine without a hole or a bump at the crossing points. With two
// crossovers in series the low band needs an allpass at the UPPER frequency or
// -- Linkwitz-Riley 3-band split ---------------------------------------------
// The multiband compressor's crossover. LR4 bands sum to an ALLPASS - flat
// magnitude, shifted phase - which is what lets you split, process and
// recombine without a hole or a bump at the crossing points.
//
// With TWO crossovers in series that no longer holds by itself: the low band
// leaves as LP1 while mid+high leave as HP1 * (LP2+HP2) = HP1 * allpass(x2), so
// the two halves meet with a phase error wherever LP1 and HP1 overlap. Passing
// the low band through the same allpass restores it. The error is small when
// the crossovers are far apart and grows as they close, which is why the second
// section below moves them together to see it.
//
// Amplitude is measured as RMS * sqrt(2), not as the largest sample: at 8 kHz
// there are only six samples per cycle and the biggest one can sit up to 13%
// below the real peak, which reads as a filter dip that is not there.
TEST_CASE ("A 3-band Linkwitz-Riley split sums flat")
{
    constexpr double sr = 48000.0;

    auto sumAmplitude = [&] (double hz, float x1, float x2, bool withAllpass)
    {
        dsp::Biquad lp1a, lp1b, hp1a, hp1b, lp2a, lp2b, hp2a, hp2b, ap1, ap2;
        lp1a.makeLowpass  (sr, x1, 0.707f); lp1b.makeLowpass  (sr, x1, 0.707f);
        hp1a.makeHighpass (sr, x1, 0.707f); hp1b.makeHighpass (sr, x1, 0.707f);
        lp2a.makeLowpass  (sr, x2, 0.707f); lp2b.makeLowpass  (sr, x2, 0.707f);
        hp2a.makeHighpass (sr, x2, 0.707f); hp2b.makeHighpass (sr, x2, 0.707f);
        ap1.makeAllpass   (sr, x2, 0.707f); ap2.makeAllpass   (sr, x2, 0.707f);

        const int n = 48000;
        double sumSq = 0.0;
        int counted = 0;
        for (int i = 0; i < n; ++i)
        {
            const float x = (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / sr);

            float low = lp1b.process (lp1a.process (x));
            // ONE second-order section: an LR4 pair sums to a SECOND-order
            // allpass, so cascading two here would apply twice the phase the
            // mid and high bands actually picked up.
            if (withAllpass) low = ap1.process (low);

            const float above = hp1b.process (hp1a.process (x));
            const float mid   = lp2b.process (lp2a.process (above));
            const float high  = hp2b.process (hp2a.process (above));

            const float sum = low + mid + high;
            if (i > n / 2) { sumSq += (double) sum * sum; ++counted; }
        }
        return (float) (std::sqrt (sumSq / counted) * std::sqrt (2.0));
    };

    SECTION ("with the allpass the sum is unity at every frequency")
    {
        for (double hz : { 50.0, 200.0, 600.0, 3000.0, 8000.0 })
            CHECK (sumAmplitude (hz, 200.0f, 3000.0f, true) == Approx (1.0f).margin (0.01f));
    }

    SECTION ("without it the bands no longer sum flat")
    {
        // Crossovers close together (200 / 800) so the phase error is audible
        // rather than academic. Measured at the lower crossover, where the low
        // and mid bands overlap most.
        const float withAp    = sumAmplitude (200.0, 200.0f, 800.0f, true);
        const float withoutAp = sumAmplitude (200.0, 200.0f, 800.0f, false);

        CHECK (withAp == Approx (1.0f).margin (0.01f));
        CHECK (std::abs (withoutAp - 1.0f) > 0.05f);   // a real deviation, not noise
    }
}

TEST_CASE ("Vocoder transfers the modulator envelope onto matching carrier bands")
{
    constexpr double sr = 48000.0;
    constexpr int samples = 48000;

    auto render = [&] (float carrierHz, bool silentModulator)
    {
        dsp::VocoderBank bank;
        bank.prepare (sr);
        bank.configure (16, 100.0f, 8000.0f, 0.0f, 1.0f, 2.0f, 100.0f, 0.0f);
        double energy = 0.0;
        for (int i = 0; i < samples; ++i)
        {
            const float mod = silentModulator ? 0.0f : (float) (0.8 * std::sin (
                2.0 * juce::MathConstants<double>::pi * 440.0 * i / sr));
            const float carrier = (float) (0.8 * std::sin (
                2.0 * juce::MathConstants<double>::pi * carrierHz * i / sr));
            const auto frame = bank.process (mod, mod, carrier, carrier);
            if (i >= samples / 2)
                energy += (double) frame.left * frame.left;
        }
        return std::sqrt (energy / (samples / 2));
    };

    const double matching = render (440.0f, false);
    const double distant = render (5000.0f, false);
    const double silent = render (440.0f, true);
    CHECK (matching > 0.005);
    CHECK (matching > distant * 8.0);
    CHECK (silent < 1.0e-7);
}

TEST_CASE ("Six-operator keyboard prototype is bounded and velocity-expressive")
{
    using namespace dsp::keys;
    const std::array<FmPatch, 4> patches {
        electricPianoPatch(), bellPatch(), malletPatch(), bassPatch()
    };

    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const auto& patch : patches)
        {
            FmVoice voice;
            voice.prepare (rate);
            voice.noteOn (60, 0.82f, patch);
            float peak = 0.0f;
            double energy = 0.0;
            bool finite = true;
            const int samples = (int) rate;
            for (int sample = 0; sample < samples; ++sample)
            {
                if (sample == samples / 2) voice.noteOff();
                const float value = voice.next();
                finite = finite && std::isfinite (value);
                peak = std::max (peak, std::abs (value));
                energy += (double) value * value;
            }
            INFO ("rate " << rate << ", algorithm " << patch.algorithm);
            CHECK (finite);
            CHECK (peak > 0.003f);
            CHECK (peak < 1.0f);
            CHECK (energy > 0.01);
        }

    auto renderEnergy = [] (float velocity)
    {
        FmVoice voice;
        voice.prepare (48000.0);
        voice.noteOn (64, velocity, electricPianoPatch());
        double energy = 0.0, differenceEnergy = 0.0;
        float previous = 0.0f;
        for (int sample = 0; sample < 24000; ++sample)
        {
            const float value = voice.next();
            if (sample > 256)
            {
                energy += (double) value * value;
                const float difference = value - previous;
                differenceEnergy += (double) difference * difference;
            }
            previous = value;
        }
        return std::array<double, 2> { energy, differenceEnergy };
    };
    const auto soft = renderEnergy (0.25f);
    const auto hard = renderEnergy (1.0f);
    CHECK (hard[0] > soft[0] * 1.4);
    CHECK (hard[1] / hard[0] > soft[1] / soft[0] * 1.08);
}

TEST_CASE ("Tonewheel prototype covers drawbars percussion click and deterministic voices")
{
    using namespace dsp::keys;
    TonewheelPatch fundamental, upper;
    fundamental.drawbars.fill (0.0f);
    upper.drawbars.fill (0.0f);
    fundamental.drawbars[2] = 1.0f; // 8-foot fundamental
    upper.drawbars[8] = 1.0f;       // 1-foot upper harmonic
    for (auto* patch : { &fundamental, &upper })
    {
        patch->keyClick = 0.0f;
        patch->leakage = 0.0f;
        patch->percussion = 0.0f;
        patch->chorusVibrato = 0.0f;
        patch->outputGain = 0.35f;
    }

    auto derivativeRatio = [] (const TonewheelPatch& patch)
    {
        TonewheelVoice voice;
        voice.prepare (48000.0);
        voice.noteOn (60, 1.0f, patch);
        double energy = 0.0, differenceEnergy = 0.0;
        float previous = 0.0f;
        for (int sample = 0; sample < 24000; ++sample)
        {
            const float value = voice.next (0.0f);
            if (sample > 512)
            {
                energy += (double) value * value;
                const float difference = value - previous;
                differenceEnergy += (double) difference * difference;
            }
            previous = value;
        }
        return differenceEnergy / energy;
    };
    CHECK (derivativeRatio (upper) > derivativeRatio (fundamental) * 30.0);

    TonewheelPatch transient;
    transient.drawbars.fill (0.0f);
    transient.leakage = 0.0f;
    transient.keyClick = 0.4f;
    transient.percussion = 0.8f;
    transient.outputGain = 0.5f;
    TonewheelVoice a, b;
    a.prepare (48000.0); b.prepare (48000.0);
    a.noteOn (67, 0.9f, transient); b.noteOn (67, 0.9f, transient);
    double early = 0.0, late = 0.0;
    float maxDifference = 0.0f;
    for (int sample = 0; sample < 48000; ++sample)
    {
        const float first = a.next (0.0f);
        const float second = b.next (0.0f);
        maxDifference = std::max (maxDifference, std::abs (first - second));
        if (sample < 4000) early += (double) first * first;
        if (sample > 40000) late += (double) first * first;
    }
    CHECK (maxDifference < 1.0e-8f);
    CHECK (early > late * 12.0);
}

TEST_CASE ("Rotary speaker accelerates smoothly and produces a moving stereo image")
{
    dsp::keys::RotarySpeaker rotary;
    rotary.prepare (48000.0);
    double sideEnergy = 0.0, totalEnergy = 0.0;
    bool finite = true;
    for (int sample = 0; sample < 144000; ++sample)
    {
        if (sample == 9600) rotary.setFast (true);
        const float input = 0.35f * std::sin (dsp::keys::twoPi * 220.0f
                                             * (float) sample / 48000.0f);
        const auto output = rotary.process (input);
        finite = finite && std::isfinite (output[0]) && std::isfinite (output[1]);
        if (sample > 24000)
        {
            const double side = (double) output[0] - output[1];
            sideEnergy += side * side;
            totalEnergy += (double) output[0] * output[0]
                         + (double) output[1] * output[1];
        }
    }
    CHECK (finite);
    CHECK (sideEnergy > totalEnergy * 0.01);
    CHECK (rotary.currentHornHz() > 6.0f);
    CHECK (rotary.currentDrumHz() > 4.8f);
}

TEST_CASE ("SampleVoice granular mode releases cleanly even with loopUntilRelease")
{
    juce::AudioBuffer<float> sample (1, 48000);
    for (int i = 0; i < 48000; ++i)
        sample.setSample (0, i, 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / 48000.0f));

    dsp::SampleVoice voice;
    voice.setOutputRate (48000.0);

    dsp::SampleSettings settings;
    settings.granular = true;
    settings.loop = true;
    settings.loopUntilRelease = true;
    settings.useSeparateLoopRange = true;
    settings.loopStart01 = 0.1;
    settings.loopEnd01 = 0.8;
    settings.env = { 0.002f, 0.01f, 1.0f, 0.02f };

    voice.start (&sample, 48000.0, 60, 1.0f, settings);
    juce::AudioBuffer<float> out (2, 256);
    for (int b = 0; b < 10; ++b)
    {
        out.clear();
        voice.renderAdd (out, 0, 256);
    }
    REQUIRE (voice.isActive());

    voice.stop (true);
    for (int b = 0; b < 40 && voice.isActive(); ++b)
    {
        out.clear();
        voice.renderAdd (out, 0, 256);
    }
    CHECK_FALSE (voice.isActive());
}

TEST_CASE ("RadioSimulator and Reverb invalidate cached filter coefficients across sample-rate changes")
{
    dsp::RadioSimulator radio;
    dsp::RadioParams rp;
    rp.model = dsp::RadioModel::custom;
    rp.lowCutHz = 300.0f;
    rp.highCutHz = 3000.0f;
    rp.noise = 0.0f;
    rp.staticAmount = 0.0f;
    rp.hum = 0.0f;

    radio.prepare (44100.0);
    for (int i = 0; i < 512; ++i)
        (void) radio.process (0.2f * std::sin (0.1f * (float) i), 0.2f * std::sin (0.1f * (float) i), rp);

    // Re-prepare at 96 kHz with the exact same cutoff parameters; output must match a fresh 96 kHz instance.
    radio.prepare (96000.0);
    dsp::RadioSimulator fresh;
    fresh.prepare (96000.0);
    float maxDiff = 0.0f;
    for (int i = 0; i < 1024; ++i)
    {
        const float x = 0.25f * std::sin (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) i / 96000.0f);
        const auto a = radio.process (x, x, rp);
        const auto b = fresh.process (x, x, rp);
        maxDiff = std::max (maxDiff, std::abs (a.left - b.left));
    }
    CHECK (maxDiff < 1.0e-5f);

    dsp::Reverb rev, freshRev;
    rev.prepare (44100.0);
    rev.setLowCut (400.0f);
    for (int i = 0; i < 256; ++i)
    {
        float l = 0.2f, r = 0.2f;
        rev.process (l, r);
    }
    rev.prepare (96000.0);
    rev.setLowCut (400.0f);
    freshRev.prepare (96000.0);
    freshRev.setLowCut (400.0f);
    float revDiff = 0.0f;
    for (int i = 0; i < 1024; ++i)
    {
        float l1 = i == 0 ? 1.0f : 0.0f, r1 = l1;
        float l2 = l1, r2 = l1;
        rev.process (l1, r1);
        freshRev.process (l2, r2);
        revDiff = std::max (revDiff, std::abs (l1 - l2));
    }
    CHECK (revDiff < 1.0e-5f);
}
