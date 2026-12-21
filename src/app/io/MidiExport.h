#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>
#include "../model/ProjectModel.h"
#include "ExportFileTransaction.h"

namespace dishsoap::midiexport
{
    // Write the project's MIDI tracks to a Standard MIDI File (format 1).
    //
    // Track 0 is a meta track (tempo + time signature); each MIDI track in the
    // model becomes its own MIDI track, with its clips flattened to absolute
    // timeline positions (a clip only contributes the notes inside its window,
    // exactly as the engine renders them). Model beats map directly to ticks;
    // tempo/time-signature changes live in the meta track. MIDI tempo events are
    // stepwise, so a Dish Soap linear ramp is sampled every sixteenth note.
    // Returns false if nothing could be written.
    inline bool writeProject (ProjectModel& model, const juce::File& file)
    {
        constexpr int ppq = 960;

        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (ppq);

        // Meta track: tempo + time signature.
        juce::MidiMessageSequence meta;
        const auto tempoMap = model.tempoMap();
        for (size_t i = 0; i < tempoMap.points.size(); ++i)
        {
            const auto& point = tempoMap.points[i];
            const double end = i + 1 < tempoMap.points.size()
                                 ? tempoMap.points[i + 1].quarter : point.quarter;
            const double step = point.linearToNext ? 0.25 : juce::jmax (0.25, end - point.quarter);
            for (double q = point.quarter; q <= end + 1.0e-9; q += step)
            {
                const double bpm = tempoMap.bpmAtQuarter (juce::jmin (q, end));
                auto msg = juce::MidiMessage::tempoMetaEvent (
                    (int) (60'000'000.0 / juce::jmax (1.0, bpm)));
                msg.setTimeStamp (juce::jmin (q, end) * (double) ppq);
                meta.addEvent (msg);
                if (! point.linearToNext)
                    break;
            }
        }
        for (const auto& point : model.timeSignatureMap().points)
        {
            auto msg = juce::MidiMessage::timeSignatureMetaEvent (
                point.signature.num, point.signature.den);
            msg.setTimeStamp (point.quarter * (double) ppq);
            meta.addEvent (msg);
        }
        mf.addTrack (meta);

        int midiTracks = 0;
        for (auto track : model.tracks())
        {
            if (track[ids::kind].toString() != "midi")
                continue;

            juce::MidiMessageSequence seq;
            seq.addEvent (juce::MidiMessage::textMetaEvent (3, track[ids::name].toString()));   // track name
            const auto mpeZone = ProjectModel::getTrackMpeZone (track);
            struct ExportNote
            {
                double onQ = 0.0, offQ = 0.0;
                int note = 60;
                float velocity = 1.0f;
                juce::ValueTree sourceNote;
            };
            std::vector<ExportNote> mpeNotes;
            const auto drumMap = ProjectModel::getDrumMap (track);

            for (auto clip : track.getChildWithName (ids::Clips))
            {
                // Muted clips are silent on playback, so they stay out of the
                // exported file too - the .mid should match what you hear.
                if (ProjectModel::getClipMuted (clip))
                    continue;

                auto source = model.getSourceById (clip[ids::contentRef]);
                if (! source.isValid() || source[ids::type].toString() != "midi")
                    continue;

                const double clipStartQ = (double) clip.getProperty (ids::start, 0.0);
                const double clipLenQ   = (double) clip.getProperty (ids::length, 0.0);
                const double offsetQ    = (double) clip.getProperty (ids::contentOffset, 0.0);
                const double loopLenQ   = (double) clip.getProperty (ids::loopLength, 0.0);
                const double windowQ    = loopLenQ > 0.0 ? loopLenQ : clipLenQ;
                const int numReps       = loopLenQ > 0.0
                    ? (int) std::ceil (clipLenQ / loopLenQ) : 1;
                const auto patternChain = model.getDrumPatternChain (clip);

                for (int rep = 0; rep < numReps; ++rep)
                {
                    const int variation = patternChain[
                        (size_t) (rep % (int) patternChain.size())];
                    const auto patternSource =
                        ProjectModel::getDrumVariation (source, variation);
                    const double repStartQ = clipStartQ + rep * windowQ;
                    const double repEndQ = juce::jmin (clipStartQ + clipLenQ,
                                                       repStartQ + windowQ);
                    struct IndexedNote { juce::ValueTree note; int sourceIndex = 0; };
                    std::vector<IndexedNote> orderedNotes;
                    int sourceIndex = 0;
                    for (auto note : ProjectModel::getNotes (patternSource))
                        orderedNotes.push_back ({ note, sourceIndex++ });
                    std::stable_sort (orderedNotes.begin(), orderedNotes.end(),
                        [] (const IndexedNote& a, const IndexedNote& b)
                        {
                            return (double) a.note.getProperty (ids::start, 0.0)
                                 < (double) b.note.getProperty (ids::start, 0.0);
                        });

                    bool previousFired = false;
                    for (const auto& indexed : orderedNotes)
                    {
                        const auto note = indexed.note;
                        const double srcStartQ = (double) note.getProperty (ids::start, 0.0);
                        if (srcStartQ < offsetQ || srcStartQ >= offsetQ + windowQ)
                            continue;
                        if (! ProjectModel::isPadAudible (
                                drumMap, (int) note[ids::note]))
                            continue;

                        const double tlStartQ = repStartQ + (srcStartQ - offsetQ);
                        if (tlStartQ >= repEndQ)
                            continue;

                        // Same condition → probability order as playback, with
                        // the same chronological previous-note state.
                        const double prob = ProjectModel::getNoteProbability (note);
                        const bool conditionPassed = music::conditionAllows (
                            ProjectModel::getNoteCondition (note),
                            ProjectModel::getNoteConditionCycle (note), rep,
                            model.getFillMode(), previousFired);
                        const bool fired = conditionPassed && music::noteFires (
                            music::kProbabilitySeed, indexed.sourceIndex, rep, prob);
                        previousFired = fired;
                        if (! fired)
                            continue;
                        const double tlEndQ = juce::jmin (
                            tlStartQ + (double) note.getProperty (ids::length, 0.0),
                            repEndQ);
                        const int noteNum = (int) note[ids::note];
                        const float vel = juce::jlimit (
                            0.0f, 1.0f, (float) note[ids::velocity]);
                        const int chan = ProjectModel::getNoteChannel (note);
                        const int ratchet = ProjectModel::getNoteRatchet (note);
                        const double subLenQ = juce::jmax (
                            0.0, tlEndQ - tlStartQ) / (double) ratchet;

                        for (int r = 0; r < ratchet; ++r)
                        {
                            const double onQ = tlStartQ + r * subLenQ;
                            // Preserve full authored length for normal notes;
                            // only ratchet subdivisions get a slight articulation gap.
                            const double offQ = ratchet > 1
                                ? juce::jmax (onQ, onQ + subLenQ * 0.9)
                                : juce::jmax (onQ, tlEndQ);
                            if (mpeZone.enabled)
                                mpeNotes.push_back ({ onQ, offQ, noteNum, vel, note });
                            else
                            {
                                seq.addEvent (juce::MidiMessage::noteOn (
                                    chan, noteNum, vel), onQ * ppq);
                                seq.addEvent (juce::MidiMessage::noteOff (
                                    chan, noteNum), offQ * ppq);
                            }
                        }
                    }

                    // Controllers are shared by all drum variations and repeat
                    // with the same source window as the notes.
                    for (auto lane : ProjectModel::getControllers (source))
                    {
                        const auto paramRef = lane[ids::paramRef].toString();
                        for (const auto& point : ProjectModel::renderControllerLane (
                                 lane, offsetQ, offsetQ + windowQ))
                        {
                            const double eventQ = repStartQ + point.quarter - offsetQ;
                            if (eventQ >= repEndQ)
                                continue;
                            if (auto msg = ProjectModel::controllerToMidi (
                                    paramRef, point.value))
                                seq.addEvent (*msg, eventQ * ppq);
                        }
                    }
                }
            }

            if (mpeZone.enabled)
            {
                for (const auto metadata : juce::MPEMessages::clearAllZones())
                    seq.addEvent (metadata.getMessage(), 0.0);
                const auto setup = mpeZone.upper
                    ? juce::MPEMessages::setUpperZone (mpeZone.members, mpeZone.pitchRange, 2)
                    : juce::MPEMessages::setLowerZone (mpeZone.members, mpeZone.pitchRange, 2);
                for (const auto metadata : setup)
                    seq.addEvent (metadata.getMessage(), 0.0);

                std::vector<music::TimedSpan> spans;
                spans.reserve (mpeNotes.size());
                for (const auto& note : mpeNotes)
                    spans.push_back ({ note.onQ, note.offQ - note.onQ });
                const auto channels = music::allocateMpeChannels (spans, mpeZone);
                music::applyMpeVoiceSteals (spans, channels);
                static const juce::String dimensions[] { "pitch", "pressure", "timbre" };

                for (size_t i = 0; i < mpeNotes.size(); ++i)
                {
                    const auto& note = mpeNotes[i];
                    const double effectiveOffQ = note.onQ + spans[i].length;
                    const double resetQ = juce::jmax (note.onQ, effectiveOffQ - 1.0 / ppq);
                    const int channel = channels[i];
                    for (int d = 0; d < 3; ++d)
                    {
                        const float neutral = d == 0 ? 0.5f : (d == 2 ? 0.5f : 0.0f);
                        seq.addEvent (ProjectModel::noteExpressionToMidi (
                            dimensions[d], channel, neutral), note.onQ * ppq);
                    }

                    const double sourceLengthQ = juce::jmax (
                        1.0e-9, (double) note.sourceNote.getProperty (ids::length, 0.0));
                    for (const auto lane : ProjectModel::getNoteExpressions (note.sourceNote))
                    {
                        const auto dimension = lane[ids::paramRef].toString();
                        if (dimension != "pitch" && dimension != "pressure"
                            && dimension != "timbre")
                            continue;
                        for (const auto point : lane)
                        {
                            const double position = juce::jlimit (
                                0.0, 1.0,
                                (double) point.getProperty (ids::time, 0.0) / sourceLengthQ);
                            auto message = ProjectModel::noteExpressionToMidi (
                                dimension, channel, (float) point[ids::value]);
                            seq.addEvent (message, juce::jmin (
                                resetQ, note.onQ + position * (effectiveOffQ - note.onQ)) * ppq);
                        }
                    }

                    seq.addEvent (juce::MidiMessage::noteOn (
                        channel, note.note, note.velocity), note.onQ * ppq);
                    seq.addEvent (ProjectModel::noteExpressionToMidi (
                        "pitch", channel, 0.5f), resetQ * ppq);
                    seq.addEvent (ProjectModel::noteExpressionToMidi (
                        "pressure", channel, 0.0f), resetQ * ppq);
                    seq.addEvent (ProjectModel::noteExpressionToMidi (
                        "timbre", channel, 0.5f), resetQ * ppq);
                    seq.addEvent (juce::MidiMessage::noteOff (
                        channel, note.note), effectiveOffQ * ppq);
                }
            }

            seq.updateMatchedPairs();
            mf.addTrack (seq);
            ++midiTracks;
        }

        if (midiTracks == 0)
            return false;   // nothing to export

        ExportFileTransaction transaction (file);
        auto stream = transaction.createStream();
        if (stream == nullptr)
            return false;
        const bool wrote = mf.writeTo (*stream);
        stream.reset();
        return wrote && transaction.commit();
    }
}
