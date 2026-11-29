#pragma once

#include "ProjectModel.h"
#include <cstddef>
#include <iterator>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace dishsoap::midi_take
{
    struct Note
    {
        int note = 60;
        double start = 0.0;
        double length = 0.0;
        float velocity = 0.0f;
        int channel = 1;
    };

    struct Point
    {
        juce::String paramRef;
        double time = 0.0;
        float value = 0.0f;
        int channel = 1;
    };

    struct Take
    {
        std::vector<Note> notes;
        std::vector<Point> points;
        double contentEnd = 0.0;
    };

    struct Pass
    {
        std::size_t begin = 0;
        std::size_t end = 0;
        double timelineStart = 0.0;
        double timelineEnd = 0.0;
    };

    struct ActiveNote
    {
        int channel = 1;
        int note = 60;
        float velocity = 0.0f;
    };

    class StepChordState
    {
    public:
        bool press (int channel, int note)
        {
            return held.insert ({ channel, note }).second;
        }

        // True means this release completed the current chord and the step
        // cursor may advance. Unknown/duplicate note-offs do nothing.
        bool release (int channel, int note)
        {
            return held.erase ({ channel, note }) > 0 && held.empty();
        }

        bool empty() const noexcept { return held.empty(); }
        void clear() { held.clear(); }

    private:
        std::set<std::pair<int, int>> held;
    };

    // Divide a recording at backwards playhead jumps. The first pass may begin
    // part-way through the loop; completed passes end at loopEnd, and every
    // later pass restarts at loopStart. All MIDI record modes need this mapping,
    // even when they ultimately merge the passes into one Source.
    template <typename Container>
    std::vector<Pass> passes (const Container& events,
                              double recordingStart, double recordingEnd,
                              bool loopEnabled, double loopStart, double loopEnd)
    {
        std::vector<Pass> result;
        if (events.empty())
            return result;

        std::vector<std::size_t> starts { 0 };
        if (loopEnabled && loopEnd > loopStart)
            for (std::size_t i = 1; i < events.size(); ++i)
                if (events[i].time < events[i - 1].time - 1.0e-6)
                    starts.push_back (i);

        result.reserve (starts.size());
        for (std::size_t i = 0; i < starts.size(); ++i)
            result.push_back ({ starts[i],
                                i + 1 < starts.size() ? starts[i + 1] : events.size(),
                                i == 0 ? recordingStart : loopStart,
                                i + 1 < starts.size() ? loopEnd : recordingEnd });
        return result;
    }

    // The audio engine records a sample offset at every loop wrap. Prefer
    // those markers when available: timestamp reversal alone cannot discover
    // an empty pass, or a first event that arrives only after the first wrap.
    // `captureSample` is monotonic even though the event's timeline time wraps.
    template <typename Container, typename BoundaryContainer>
    std::vector<Pass> passes (const Container& events,
                              double recordingStart, double recordingEnd,
                              bool loopEnabled, double loopStart, double loopEnd,
                              const BoundaryContainer& loopBoundaries)
    {
        if (! loopEnabled || loopEnd <= loopStart || loopBoundaries.empty())
            return passes (events, recordingStart, recordingEnd,
                           loopEnabled, loopStart, loopEnd);
        if (events.empty())
            return {};

        std::vector<Pass> result;
        result.reserve (loopBoundaries.size() + 1);
        std::size_t begin = 0;
        for (std::size_t pass = 0; pass < loopBoundaries.size(); ++pass)
        {
            const auto boundary = loopBoundaries[pass];
            std::size_t end = begin;
            while (end < events.size() && events[end].captureSample < boundary)
                ++end;
            result.push_back ({ begin, end,
                                pass == 0 ? recordingStart : loopStart,
                                loopEnd });
            begin = end;
        }
        result.push_back ({ begin, events.size(), loopStart, recordingEnd });
        return result;
    }

    // Pair one monotonic pass of timestamped MIDI input. The iterator value is
    // intentionally duck-typed (`time` + `msg`) so the audio/MIDI-thread ring
    // event stays private to MainComponent while this correctness-critical
    // transformation remains headlessly testable.
    template <typename Iterator>
    Take build (Iterator begin, Iterator end, double segmentStart, double segmentEnd,
                const std::vector<ActiveNote>& activeAtStart = {},
                std::vector<ActiveNote>* activeAtEnd = nullptr)
    {
        Take result;
        struct Held
        {
            double time = 0.0;
            juce::MidiMessage msg;
        };
        std::map<std::pair<int, int>, Held> held;

        for (const auto& active : activeAtStart)
            held[{ active.channel, active.note }] = {
                segmentStart,
                juce::MidiMessage::noteOn (active.channel, active.note, active.velocity) };

        auto closeNote = [&] (const Held& on, double offTime)
        {
            const double start = juce::jmax (0.0, on.time - segmentStart);
            const double length = juce::jmax (0.05, offTime - on.time);
            result.notes.push_back ({ on.msg.getNoteNumber(), start, length,
                                      on.msg.getFloatVelocity(), on.msg.getChannel() });
            result.contentEnd = juce::jmax (result.contentEnd, start + length);
        };

        for (auto it = begin; it != end; ++it)
        {
            const auto& event = *it;
            const auto key = std::pair { event.msg.getChannel(),
                                         event.msg.getNoteNumber() };
            if (event.msg.isNoteOn())
            {
                // Some controllers retrigger a key before sending the old
                // note-off. Close the prior voice at the retrigger instead of
                // overwriting it in the held-note map and losing it forever.
                if (const auto previous = held.find (key); previous != held.end())
                    closeNote (previous->second, event.time);
                held[key] = { event.time, event.msg };
            }
            else if (event.msg.isNoteOff())
            {
                if (const auto on = held.find (key); on != held.end())
                {
                    closeNote (on->second, event.time);
                    held.erase (on);
                }
            }
            else
            {
                juce::String paramRef;
                float value = 0.0f;
                if (ProjectModel::midiToController (event.msg, paramRef, value))
                {
                    const double relative = juce::jmax (0.0, event.time - segmentStart);
                    result.points.push_back ({ paramRef, relative, value,
                                               event.msg.getChannel() });
                    // Controller-only takes still need a clip long enough to
                    // contain their last recorded event.
                    result.contentEnd = juce::jmax (result.contentEnd,
                                                    relative + 1.0e-4);
                }
            }
        }

        if (activeAtEnd != nullptr)
        {
            activeAtEnd->clear();
            activeAtEnd->reserve (held.size());
            for (const auto& [key, on] : held)
                activeAtEnd->push_back ({ key.first, key.second,
                                          on.msg.getFloatVelocity() });
        }

        for (const auto& [key, on] : held)
        {
            juce::ignoreUnused (key);
            closeNote (on, segmentEnd);
        }
        return result;
    }
}
