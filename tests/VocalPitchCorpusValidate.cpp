#include "dsp/VocalPitchAnalysis.h"
#include "dsp/VocalPitchValidation.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <iomanip>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>

namespace
{
    struct Totals
    {
        int fixtures = 0;
        int frames = 0;
        int truePositive = 0;
        int falsePositive = 0;
        int falseNegative = 0;
        int referenceUnvoiced = 0;
        int pitchFrames = 0;
        int octaveErrors = 0;
        int matchedNotes = 0;
        int missedNotes = 0;
        int extraNotes = 0;
        int pitchFixtures = 0;
        int boundaryFixtures = 0;
        double medianCentsSum = 0.0;
        double p95CentsSum = 0.0;
        double medianBoundarySum = 0.0;
    };

    double ratio (int numerator, int denominator)
    {
        return denominator > 0 ? (double) numerator / (double) denominator : 0.0;
    }

    juce::String displayNumber (double value, int decimals = 2)
    {
        return juce::String (value, decimals);
    }

    const char* suitabilityName (dishsoap::dsp::vocal::SuitabilityLevel level)
    {
        using Level = dishsoap::dsp::vocal::SuitabilityLevel;
        if (level == Level::suitable) return "suitable";
        if (level == Level::review) return "review";
        return "unsuitable";
    }

    bool decodeMono (const juce::File& file, juce::AudioFormatManager& formats,
                     std::vector<float>& mono, double& sampleRate)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0
            || reader->lengthInSamples > std::numeric_limits<int>::max())
            return false;
        juce::AudioBuffer<float> audio ((int) reader->numChannels,
                                        (int) reader->lengthInSamples);
        if (! reader->read (&audio, 0, audio.getNumSamples(), 0, true, true)) return false;
        mono.assign ((size_t) audio.getNumSamples(), 0.0f);
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                mono[(size_t) sample] += audio.getSample (channel, sample)
                    / (float) audio.getNumChannels();
        sampleRate = reader->sampleRate;
        return std::isfinite (sampleRate) && sampleRate >= 8000.0;
    }

    bool parseAnnotatedReference (const juce::File& file, double duration,
                                  dishsoap::dsp::vocal::ValidationReference& reference)
    {
        juce::StringArray lines;
        if (! file.existsAsFile()) return false;
        file.readLines (lines);
        if (lines.isEmpty()) return false;
        int headerLine = -1;
        double declaredDuration = 0.0;
        for (int index = 0; index < lines.size(); ++index)
        {
            const auto line = lines[index].trim();
            if (line.startsWith ("Sequence,"))
            {
                headerLine = index;
                break;
            }
            if (line.containsOnly ("0123456789.") && line.containsChar ('.'))
                declaredDuration = line.getDoubleValue();
        }
        if (headerLine < 0 || declaredDuration <= 0.0) return false;
        double timeScale = duration / declaredDuration;
        if (std::abs (timeScale - 1.0) <= 0.05)
            timeScale = 1.0;
        else if (timeScale < 0.45 || timeScale > 0.55)
            return false;

        reference = {};
        reference.startSeconds = 0.0;
        reference.endSeconds = duration;
        for (int lineIndex = headerLine + 1; lineIndex < lines.size(); ++lineIndex)
        {
            const auto line = lines[lineIndex].trim();
            if (line.isEmpty()) continue;
            juce::StringArray columns;
            columns.addTokens (line, ",", "\"");
            if (columns.size() < 15) return false;
            const double start = columns[1].trim().getDoubleValue() * timeScale;
            const double end = columns[2].trim().getDoubleValue() * timeScale;
            const auto type = columns[4].trim();
            if (end <= start && std::abs (end - start) <= 1.0e-9) continue;
            if (! std::isfinite (start) || ! std::isfinite (end)
                || start < 0.0 || end <= start || end > duration + 0.02)
                return false;
            if (type.equalsIgnoreCase ("Sound"))
            {
                const float midi = columns[11].trim().getFloatValue();
                if (std::isfinite (midi) && midi > 0.0f && midi <= 127.0f)
                    reference.notes.push_back ({ start, std::min (end, duration), midi });
                else
                    reference.voicedOnly.push_back ({ start, std::min (end, duration) });
            }
            else if (type.equalsIgnoreCase ("Transition"))
                reference.voicedOnly.push_back ({ start, std::min (end, duration) });
            else if (! type.equalsIgnoreCase ("Rest"))
                return false;
        }
        return (! reference.notes.empty() || ! reference.voicedOnly.empty())
            && dishsoap::dsp::vocal::validReference (reference);
    }

    bool addPitchContour (const juce::File& file, double duration,
                          dishsoap::dsp::vocal::ValidationReference& reference)
    {
        juce::StringArray lines;
        if (! file.existsAsFile()) return false;
        file.readLines (lines);
        if (lines.size() < 2) return false;
        struct RawPoint { double seconds = 0.0; double hz = 0.0; };
        std::vector<RawPoint> raw;
        double finalTime = 0.0;
        for (int index = 1; index < lines.size(); ++index)
        {
            juce::StringArray columns;
            columns.addTokens (lines[index], ",", "\"");
            if (columns.size() < 2) continue;
            const double seconds = columns[0].trim().getDoubleValue();
            const double hz = columns[1].trim().getDoubleValue();
            if (! std::isfinite (seconds) || ! std::isfinite (hz) || seconds < 0.0)
                return false;
            finalTime = std::max (finalTime, seconds);
            if (hz > 20.0 && hz < 5000.0) raw.push_back ({ seconds, hz });
        }
        if (raw.empty() || finalTime <= 0.0) return false;
        double timeScale = duration / finalTime;
        if (std::abs (timeScale - 1.0) <= 0.05)
            timeScale = 1.0;
        else if (timeScale < 0.45 || timeScale > 0.55)
            return false;
        reference.pitchCurve.clear();
        reference.pitchCurve.reserve (raw.size());
        for (const auto& point : raw)
        {
            const double seconds = std::min (duration, point.seconds * timeScale);
            const float midi = (float) dishsoap::dsp::midiNoteForHz (point.hz);
            reference.pitchCurve.push_back ({ seconds, midi });
        }
        return dishsoap::dsp::vocal::validReference (reference);
    }

    void addReport (Totals& totals, const dishsoap::dsp::vocal::ValidationReport& report)
    {
        ++totals.fixtures;
        totals.frames += report.evaluatedFrames;
        totals.truePositive += report.truePositiveVoicedFrames;
        totals.falsePositive += report.falsePositiveVoicedFrames;
        totals.falseNegative += report.falseNegativeVoicedFrames;
        totals.referenceUnvoiced += report.evaluatedFrames
            - report.truePositiveVoicedFrames - report.falseNegativeVoicedFrames;
        totals.pitchFrames += report.pitchComparedFrames;
        totals.octaveErrors += report.octaveErrorFrames;
        totals.matchedNotes += report.matchedNotes;
        totals.missedNotes += report.missedNotes;
        totals.extraNotes += report.extraNotes;
        if (report.pitchComparedFrames > 0)
        {
            ++totals.pitchFixtures;
            totals.medianCentsSum += report.medianAbsoluteCents;
            totals.p95CentsSum += report.p95AbsoluteCents;
        }
        if (report.matchedNotes > 0)
        {
            ++totals.boundaryFixtures;
            totals.medianBoundarySum += report.medianBoundaryErrorMs;
        }
    }
}

int main (int argc, char** argv)
{
    bool verbose = false;
    juce::File fixtureRoot (DISHSOAP_VOCAL_FIXTURE_DIR);
    for (int argument = 1; argument < argc; ++argument)
    {
        const auto requested = juce::String::fromUTF8 (argv[argument]);
        if (requested == "--verbose")
        {
            verbose = true;
            continue;
        }
        fixtureRoot = juce::File::isAbsolutePath (requested)
            ? juce::File (requested)
            : juce::File::getCurrentWorkingDirectory().getChildFile (requested);
    }
    const auto manifestFile = fixtureRoot.getChildFile ("manifest.json");
    if (! manifestFile.existsAsFile())
    {
        std::cerr << "Missing fixture manifest: " << manifestFile.getFullPathName() << '\n';
        return 2;
    }

    const auto parsed = juce::JSON::parse (manifestFile);
    const auto* root = parsed.getDynamicObject();
    const auto* fixtures = root != nullptr ? root->getProperty ("fixtures").getArray() : nullptr;
    const auto* annotatedFixtures = root != nullptr
        ? root->getProperty ("annotated_fixtures").getArray() : nullptr;
    const auto* stressFixtures = root != nullptr
        ? root->getProperty ("lossless_stress_fixtures").getArray() : nullptr;
    if (root == nullptr || (int) root->getProperty ("schema") != 1 || fixtures == nullptr
        || annotatedFixtures == nullptr || stressFixtures == nullptr)
    {
        std::cerr << "Unsupported or malformed fixture manifest\n";
        return 2;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    Totals totals;
    std::cout << "# Vocal pitch real-recording baseline\n\n"
              << "Dataset: " << root->getProperty ("dataset").toString() << " ("
              << root->getProperty ("license").toString() << ")\n\n"
              << "| Fixture | MIDI | Voiced recall | Median cents | P95 cents | Octave errors | Boundary median | Notes |\n"
              << "|---|---:|---:|---:|---:|---:|---:|---:|\n";

    for (const auto& item : *fixtures)
    {
        const auto* fixture = item.getDynamicObject();
        if (fixture == nullptr) continue;
        const auto relativePath = fixture->getProperty ("file").toString();
        const auto audioFile = fixtureRoot.getChildFile (relativePath);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (audioFile));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        {
            std::cerr << "Could not read fixture: " << audioFile.getFullPathName() << '\n';
            return 3;
        }

        juce::AudioBuffer<float> audio ((int) reader->numChannels,
                                        (int) reader->lengthInSamples);
        if (! reader->read (&audio, 0, audio.getNumSamples(), 0, true, true))
        {
            std::cerr << "Could not decode fixture: " << audioFile.getFullPathName() << '\n';
            return 3;
        }
        std::vector<float> mono ((size_t) audio.getNumSamples(), 0.0f);
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                mono[(size_t) sample] += audio.getSample (channel, sample)
                    / (float) audio.getNumChannels();

        dishsoap::dsp::vocal::Options analysisOptions;
        analysisOptions.minHz = 70.0f;
        analysisOptions.maxHz = 1000.0f;
        const auto analysis = dishsoap::dsp::vocal::analyse (
            mono.data(), (int) mono.size(), reader->sampleRate, analysisOptions);
        const double referenceStart = (double) fixture->getProperty ("reference_start");
        const double referenceEnd = (double) fixture->getProperty ("reference_end");
        const float midi = (float) (double) fixture->getProperty ("midi");
        dishsoap::dsp::vocal::ValidationReference reference;
        reference.startSeconds = referenceStart;
        reference.endSeconds = referenceEnd;
        reference.notes.push_back ({ referenceStart, referenceEnd, midi });
        const auto report = dishsoap::dsp::vocal::validate (analysis, reference);
        if (! report.valid)
        {
            std::cerr << "Validation failed for fixture: " << relativePath << '\n';
            return 4;
        }
        if (verbose && report.octaveErrorFrames > 0)
            for (const auto& frame : analysis.frames)
                if (frame.seconds >= referenceStart && frame.seconds < referenceEnd
                    && frame.kind == dishsoap::dsp::vocal::FrameKind::voiced
                    && dishsoap::dsp::vocal::isOctaveError (
                        (frame.midi - midi) * 100.0f, 80.0f))
                    std::cerr << relativePath << " octave jump at "
                              << juce::String (frame.seconds, 3) << " s: MIDI "
                              << juce::String (frame.midi, 2) << ", clarity "
                              << juce::String (frame.clarity, 3) << '\n';

        addReport (totals, report);

        const auto noteSummary = juce::String (report.matchedNotes) + "/"
            + juce::String (report.missedNotes) + "/" + juce::String (report.extraNotes);
        std::cout << "| " << fixture->getProperty ("source_id").toString()
                  << " | " << displayNumber (midi, 0)
                  << " | " << displayNumber (report.voicedRecall * 100.0) << "%"
                  << " | " << displayNumber (report.medianAbsoluteCents)
                  << " | " << displayNumber (report.p95AbsoluteCents)
                  << " | " << report.octaveErrorFrames << "/" << report.pitchComparedFrames
                  << " | " << displayNumber (report.medianBoundaryErrorMs) << " ms"
                  << " | " << noteSummary << " |\n";
    }

    const double recall = ratio (totals.truePositive,
                                 totals.truePositive + totals.falseNegative);
    const double fixtureDivisor = std::max (1, totals.pitchFixtures);
    std::cout << "\nAggregate frame counts: " << totals.frames
              << "; voiced recall " << displayNumber (recall * 100.0) << "%"
              << "; octave errors " << totals.octaveErrors << "/" << totals.pitchFrames
              << ". Mean of fixture medians: "
              << displayNumber (totals.medianCentsSum / fixtureDivisor) << " cents; mean P95: "
              << displayNumber (totals.p95CentsSum / fixtureDivisor) << " cents; mean boundary median: "
              << displayNumber (totals.medianBoundarySum / fixtureDivisor) << " ms.\n";
    if (totals.referenceUnvoiced == 0)
        std::cout << "Voiced precision is not reported because this sustained-note subset has no labelled unvoiced frames.\n\n";
    else
        std::cout << "Voiced precision: " << displayNumber (100.0 * ratio (
            totals.truePositive, totals.truePositive + totals.falsePositive)) << "%.\n\n";
    std::cout
              << "Notes are shown as matched/missed/extra. The licensed subset is a narrow sustained-note baseline, not the full technique-diversity acceptance corpus.\n";

    Totals annotatedTotals;
    int unsuitableAnnotatedFixtures = 0;
    std::cout << "\n## Annotated VocalSet multi-singer baseline\n\n"
              << "| Fixture | Singer | Technique | Precision | Recall | Median cents | P95 cents | Octaves | Boundary median | Notes | Safety | Ambiguous | Jumps | Repair | Range |\n"
              << "|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|\n";
    for (const auto& item : *annotatedFixtures)
    {
        const auto* fixture = item.getDynamicObject();
        if (fixture == nullptr) continue;
        const auto sourceId = fixture->getProperty ("source_id").toString();
        std::vector<float> mono;
        double sampleRate = 0.0;
        const auto audioFile = fixtureRoot.getChildFile (
            fixture->getProperty ("audio").toString());
        if (! decodeMono (audioFile, formats, mono, sampleRate))
        {
            std::cerr << "Could not decode annotated fixture: "
                      << audioFile.getFullPathName() << '\n';
            return 6;
        }
        dishsoap::dsp::vocal::ValidationReference reference;
        const auto annotationFile = fixtureRoot.getChildFile (
            fixture->getProperty ("annotation").toString());
        if (! parseAnnotatedReference (annotationFile,
                                       (double) mono.size() / sampleRate, reference))
        {
            std::cerr << "Could not parse annotation: "
                      << annotationFile.getFullPathName() << '\n';
            return 7;
        }
        const auto contourFile = fixtureRoot.getChildFile (
            fixture->getProperty ("pitch_annotation").toString());
        if (! addPitchContour (contourFile, (double) mono.size() / sampleRate, reference))
        {
            std::cerr << "Could not parse pitch contour: "
                      << contourFile.getFullPathName() << '\n';
            return 7;
        }
        dishsoap::dsp::vocal::Options analysisOptions;
        analysisOptions.minHz = 65.0f;
        analysisOptions.maxHz = 1100.0f;
        const auto analysis = dishsoap::dsp::vocal::analyse (
            mono.data(), (int) mono.size(), sampleRate, analysisOptions);
        if (analysis.suitability.level
            == dishsoap::dsp::vocal::SuitabilityLevel::unsuitable)
            ++unsuitableAnnotatedFixtures;
        const auto report = dishsoap::dsp::vocal::validate (analysis, reference);
        if (! report.valid)
        {
            std::cerr << "Validation failed for annotated fixture: " << sourceId << '\n';
            return 8;
        }
        if (verbose)
        {
            std::cerr << sourceId << ": " << reference.notes.size()
                      << " reference notes, " << analysis.notes.size()
                      << " detected notes\n";
            for (const auto& note : analysis.notes)
                std::cerr << "  detected " << juce::String (note.startSeconds, 3)
                          << "-" << juce::String (note.endSeconds, 3)
                          << " MIDI " << juce::String (note.centerMidi, 2) << '\n';
        }
        if (verbose && report.octaveErrorFrames > 0)
            for (const auto& frame : analysis.frames)
                if (const auto* truth = dishsoap::dsp::vocal::referenceNoteAt (
                        reference, frame.seconds);
                    truth != nullptr && frame.kind == dishsoap::dsp::vocal::FrameKind::voiced
                    && dishsoap::dsp::vocal::isOctaveError (
                        (frame.midi - truth->midi) * 100.0f, 80.0f))
                    std::cerr << sourceId << " octave jump at "
                              << juce::String (frame.seconds, 3) << " s: expected "
                              << juce::String (truth->midi, 1) << ", detected "
                              << juce::String (frame.midi, 2) << '\n';
        addReport (annotatedTotals, report);
        const auto noteSummary = juce::String (report.matchedNotes) + "/"
            + juce::String (report.missedNotes) + "/" + juce::String (report.extraNotes);
        std::cout << "| " << sourceId
                  << " | " << fixture->getProperty ("singer").toString()
                  << " | " << fixture->getProperty ("technique").toString()
                  << " | " << displayNumber (report.voicedPrecision * 100.0) << "%"
                  << " | " << displayNumber (report.voicedRecall * 100.0) << "%"
                  << " | " << displayNumber (report.medianAbsoluteCents)
                  << " | " << displayNumber (report.p95AbsoluteCents)
                  << " | " << report.octaveErrorFrames << "/" << report.pitchComparedFrames
                  << " | " << displayNumber (report.medianBoundaryErrorMs) << " ms"
                  << " | " << noteSummary
                  << " | " << suitabilityName (analysis.suitability.level)
                  << " | " << displayNumber (
                      analysis.suitability.ambiguousFrameRatio * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.discontinuityRate * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.octaveCorrectionRate * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.robustPitchRangeSemitones) << " st |\n";
    }

    const double annotatedPrecision = ratio (annotatedTotals.truePositive,
        annotatedTotals.truePositive + annotatedTotals.falsePositive);
    const double annotatedRecall = ratio (annotatedTotals.truePositive,
        annotatedTotals.truePositive + annotatedTotals.falseNegative);
    const double annotatedF1 = annotatedPrecision + annotatedRecall > 0.0
        ? 2.0 * annotatedPrecision * annotatedRecall
            / (annotatedPrecision + annotatedRecall) : 0.0;
    std::cout << "\nAnnotated aggregate: " << annotatedTotals.frames << " frames; precision "
              << displayNumber (annotatedPrecision * 100.0) << "%; recall "
              << displayNumber (annotatedRecall * 100.0) << "%; F1 "
              << displayNumber (annotatedF1 * 100.0) << "%; octave errors "
              << annotatedTotals.octaveErrors << "/" << annotatedTotals.pitchFrames
              << "; mean fixture median " << displayNumber (annotatedTotals.medianCentsSum
                  / std::max (1, annotatedTotals.pitchFixtures))
              << " cents; mean fixture P95 " << displayNumber (annotatedTotals.p95CentsSum
                  / std::max (1, annotatedTotals.pitchFixtures))
              << " cents; mean boundary median "
              << displayNumber (annotatedTotals.medianBoundarySum
                  / std::max (1, annotatedTotals.boundaryFixtures)) << " ms; notes "
              << annotatedTotals.matchedNotes << "/" << annotatedTotals.missedNotes
              << "/" << annotatedTotals.extraNotes << ".\n";

    bool stressGate = ! stressFixtures->isEmpty();
    int evaluatedStressFixtures = 0;
    std::cout << "\n## Unsupported-source safety baseline\n\n"
              << "| Fixture | Technique | Expected | Result | Confidence | Ambiguous | Jumps | Octave repair | Robust range |\n"
              << "|---|---|---|---|---:|---:|---:|---:|---:|\n";
    for (const auto& item : *stressFixtures)
    {
        const auto* fixture = item.getDynamicObject();
        if (fixture == nullptr) { stressGate = false; continue; }
        std::vector<float> mono;
        double sampleRate = 0.0;
        const auto audioFile = fixtureRoot.getChildFile (
            fixture->getProperty ("file").toString());
        if (! decodeMono (audioFile, formats, mono, sampleRate))
        {
            std::cerr << "Could not decode safety fixture: "
                      << audioFile.getFullPathName() << '\n';
            return 10;
        }
        dishsoap::dsp::vocal::Options analysisOptions;
        analysisOptions.minHz = 65.0f;
        analysisOptions.maxHz = 1100.0f;
        const auto analysis = dishsoap::dsp::vocal::analyse (
            mono.data(), (int) mono.size(), sampleRate, analysisOptions);
        const auto expected = fixture->getProperty ("expected_suitability").toString();
        const auto actual = juce::String (suitabilityName (analysis.suitability.level));
        stressGate = stressGate && expected.isNotEmpty() && expected == actual;
        ++evaluatedStressFixtures;
        std::cout << "| " << fixture->getProperty ("source_id").toString()
                  << " | " << fixture->getProperty ("technique").toString()
                  << " | " << expected << " | " << actual
                  << " | " << displayNumber (analysis.suitability.confidence * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.ambiguousFrameRatio * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.discontinuityRate * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.octaveCorrectionRate * 100.0) << "%"
                  << " | " << displayNumber (
                      analysis.suitability.robustPitchRangeSemitones) << " st |\n";
    }
    stressGate = stressGate && evaluatedStressFixtures == stressFixtures->size();

    const bool sustainedGate = totals.fixtures == fixtures->size()
        && totals.octaveErrors == 0 && recall >= 0.99
        && totals.matchedNotes == (int) fixtures->size()
        && totals.missedNotes == 0 && totals.extraNotes == 0;
    const double annotatedOctaveRate = ratio (
        annotatedTotals.octaveErrors, annotatedTotals.pitchFrames);
    const bool annotatedGate = annotatedTotals.fixtures == annotatedFixtures->size()
        && unsuitableAnnotatedFixtures == 0
        && annotatedF1 >= 0.94 && annotatedOctaveRate <= 0.005
        && annotatedTotals.medianCentsSum / std::max (1, annotatedTotals.pitchFixtures) <= 12.0
        && annotatedTotals.p95CentsSum / std::max (1, annotatedTotals.pitchFixtures) <= 45.0
        && annotatedTotals.medianBoundarySum
            / std::max (1, annotatedTotals.boundaryFixtures) <= 100.0
        && annotatedTotals.matchedNotes >= 85 && annotatedTotals.missedNotes <= 10
        && annotatedTotals.extraNotes <= 15;
    if (! sustainedGate || ! annotatedGate || ! stressGate)
    {
        std::cerr << "Vocal corpus regression gate failed: sustained="
                  << (sustainedGate ? "pass" : "fail") << ", annotated="
                  << (annotatedGate ? "pass" : "fail") << ", safety="
                  << (stressGate ? "pass" : "fail") << '\n';
        return 9;
    }
    std::cout << "Automated corpus regression gates: sustained pass; annotated pass; safety pass.\n";
    return 0;
}
