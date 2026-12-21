#include <catch2/catch_test_macros.hpp>

#include "midi-effects/arpeggiator/Arpeggiator.h"
#include "SongTransport.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr juce::int64 beat = 24000;            // samples per beat at 120 BPM
    constexpr juce::int64 sixteenth = beat / 4;    // the default 1/16 rate

    juce::int64 at (double beats) { return (juce::int64) std::llround (beats * (double) beat); }

    void set (ArpeggiatorProcessor& arp, const juce::String& id, float value)
    {
        auto* parameter = arp.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    juce::MidiMessage on (int note)  { return juce::MidiMessage::noteOn (1, note, (juce::uint8) 100); }
    juce::MidiMessage off (int note) { return juce::MidiMessage::noteOff (1, note); }

    struct Key
    {
        juce::int64 time;          // render time, in samples
        juce::MidiMessage message;
    };

    struct Played
    {
        juce::int64 time, song;    // render time and song position, in samples
        int note;
        bool on;
    };

    void chord (std::vector<Key>& keys, juce::int64 time, std::initializer_list<int> notes, bool down)
    {
        for (int note : notes)
            keys.push_back ({ time, down ? on (note) : off (note) });
    }

    // Feeds `keys` through the arp from render time `from` for `samples`
    // samples, moving `song` (when given) the way PlaybackEngine does.
    void play (ArpeggiatorProcessor& arp, SongTransport* song, juce::int64 from, juce::int64 samples,
               const std::vector<Key>& keys, std::vector<Played>& out, int block = 512)
    {
        for (juce::int64 time = from; time < from + samples; time += block)
        {
            const int n = (int) std::min<juce::int64> (block, from + samples - time);
            if (song != nullptr) song->beginBlock();
            const juce::int64 songAt = song != nullptr ? song->position : time;
            juce::AudioBuffer<float> audio (2, n);
            audio.clear();
            juce::MidiBuffer midi;
            for (const auto& key : keys)
                if (key.time >= time && key.time < time + n)
                    midi.addEvent (key.message, (int) (key.time - time));
            arp.processBlock (audio, midi);
            for (const auto meta : midi)
            {
                const auto m = meta.getMessage();
                if (m.isNoteOnOrOff())
                    out.push_back ({ time + meta.samplePosition, songAt + meta.samplePosition,
                                     m.getNoteNumber(), m.isNoteOn() });
            }
            if (song != nullptr) song->endBlock (n);
        }
    }

    std::vector<Played> ons (const std::vector<Played>& events)
    {
        std::vector<Played> result;
        for (const auto& event : events)
            if (event.on) result.push_back (event);
        return result;
    }

    // Note-ons still waiting for their note-off.
    int outstanding (const std::vector<Played>& events)
    {
        std::map<int, int> held;
        for (const auto& event : events)
            held[event.note] = std::max (0, held[event.note] + (event.on ? 1 : -1));
        int count = 0;
        for (const auto& [note, number] : held) count += number;
        return count;
    }

    // Renders `clip` (keys at song positions) with playback starting at song
    // position `start`. Notes already held there begin on the first sample,
    // as PlaybackEngine's note chase starts them.
    std::vector<Played> fromSong (juce::int64 start, juce::int64 end, const std::vector<Key>& clip,
                                  void (*setup) (ArpeggiatorProcessor&) = nullptr)
    {
        ArpeggiatorProcessor arp;
        if (setup != nullptr) setup (arp);
        SongTransport song;
        song.position = start;
        arp.setPlayHead (&song);
        arp.prepareToPlay (sampleRate, 512);
        std::vector<Key> keys;
        std::map<int, bool> down;
        for (const auto& key : clip)
            if (key.time < start) down[key.message.getNoteNumber()] = key.message.isNoteOn();
        for (const auto& [note, isDown] : down)
            if (isDown) keys.push_back ({ 0, on (note) });
        for (const auto& key : clip)
            if (key.time >= start) keys.push_back ({ key.time - start, key.message });
        std::vector<Played> out;
        play (arp, &song, 0, end - start, keys, out);
        arp.setPlayHead (nullptr);
        return out;
    }

    using Event = std::tuple<juce::int64, int, bool>;

    std::vector<Event> eventsFrom (const std::vector<Played>& events, juce::int64 song)
    {
        std::vector<Event> result;
        for (const auto& event : events)
            if (event.song >= song) result.emplace_back (event.song, event.note, event.on);
        return result;
    }

    std::vector<std::pair<juce::int64, bool>> timingFrom (const std::vector<Played>& events, juce::int64 song)
    {
        std::vector<std::pair<juce::int64, bool>> result;
        for (const auto& event : events)
            if (event.song >= song) result.emplace_back (event.song, event.on);
        return result;
    }
}

TEST_CASE ("Arp steps sit on the song's grid wherever playback starts")
{
    // Chord 1 is over before the later start; chord 2 arrives 0.1 beat after
    // beat 3, between two sixteenths.
    std::vector<Key> clip;
    chord (clip, 0, { 60, 64, 67 }, true);
    chord (clip, at (2.0), { 60, 64, 67 }, false);
    chord (clip, at (3.1), { 62, 65, 69 }, true);
    chord (clip, at (5.0), { 62, 65, 69 }, false);

    const auto whole = fromSong (0, at (6.0), clip);
    const auto late = fromSong (at (2.37), at (6.0), clip);
    CHECK (eventsFrom (whole, at (2.37)) == eventsFrom (late, at (2.37)));

    // The new chord plays its step 1 the moment it arrives; every later step
    // is on the 1/16 grid counted from beat 0.
    const auto played = ons (late);
    REQUIRE (played.size() >= 6);
    CHECK (played[0].song == at (3.1));
    CHECK (played[0].note == 62);
    CHECK (played[1].song == at (3.25));
    CHECK (played[1].note == 65);
    CHECK (played[2].note == 69);
    for (size_t i = 1; i < played.size(); ++i)
        CHECK (played[i].song % sixteenth == 0);
    CHECK (outstanding (whole) == 0);
    CHECK (outstanding (late) == 0);
}

TEST_CASE ("Arp steps of a chord picked up mid-song fall on the same grid")
{
    std::vector<Key> clip;
    chord (clip, 0, { 60, 64, 67 }, true);
    chord (clip, at (4.0), { 60, 64, 67 }, false);

    const auto whole = fromSong (0, at (5.0), clip);
    const auto late = fromSong (at (2.37), at (5.0), clip);
    // The chased chord sounds at once, then joins the grid at beat 2.5.
    CHECK (ons (late).front().song == at (2.37));
    CHECK (timingFrom (whole, at (2.5)) == timingFrom (late, at (2.5)));
    CHECK (timingFrom (late, at (2.5)).size() > 10);
    CHECK (outstanding (late) == 0);
}

TEST_CASE ("An arp chord just before a grid line takes that line's step")
{
    // 240 samples before beat 2.25: the chord sounds at once and stands in
    // for the 2.25 step, so there is no sliver of a step before the line.
    std::vector<Key> clip;
    chord (clip, at (2.24), { 60, 64, 67 }, true);
    chord (clip, at (4.0), { 60, 64, 67 }, false);
    const auto played = ons (fromSong (0, at (5.0), clip));
    REQUIRE (played.size() >= 3);
    CHECK (played[0].song == at (2.24));
    CHECK (played[1].song == at (2.5));
    CHECK (played[2].song == at (2.75));
}

TEST_CASE ("Swing keeps arp steps on the song's swung grid")
{
    std::vector<Key> clip;
    chord (clip, 0, { 60, 64, 67 }, true);
    chord (clip, at (3.0), { 60, 64, 67 }, false);
    // Started mid-song: half swing moves every second sixteenth half a step late.
    const auto played = ons (fromSong (at (0.37), at (3.5), clip,
                                       [] (ArpeggiatorProcessor& arp) { set (arp, "swing", 0.5f); }));
    REQUIRE (played.size() >= 8);
    CHECK (played[0].song == at (0.37));
    // 0.37 is nearer the swung line at 0.375 than the one at 0, so it takes
    // that step and the next one is the downbeat at 0.5.
    CHECK (played[1].song == at (0.5));
    for (size_t i = 1; i < played.size(); ++i)
    {
        const auto inPair = played[i].song % (2 * sixteenth);
        CHECK ((inPair == 0 || inPair == sixteenth + sixteenth / 2));
    }
}

TEST_CASE ("Arp steps return to the grid after a loop jump and every note ends")
{
    ArpeggiatorProcessor arp;
    SongTransport song;
    song.loopStart = at (1.0);
    song.loopEnd = at (3.3);      // a 2.3-beat loop: 9.2 steps
    arp.setPlayHead (&song);
    arp.prepareToPlay (sampleRate, 480);
    const auto pass = song.loopEnd - song.loopStart;
    const auto release = song.loopEnd + 3 * pass - 2400;
    std::vector<Key> keys;        // held across three jumps
    chord (keys, 0, { 60, 64, 67 }, true);
    chord (keys, release, { 60, 64, 67 }, false);
    std::vector<Played> out;
    play (arp, &song, 0, release + at (1.5), keys, out, 480);
    arp.setPlayHead (nullptr);

    int stepsAtLoopStart = 0;
    for (const auto& step : ons (out))
    {
        CHECK (step.song % sixteenth == 0);
        if (step.song == song.loopStart && step.time >= song.loopEnd) ++stepsAtLoopStart;
    }
    CHECK (stepsAtLoopStart == 3);
    CHECK (outstanding (out) == 0);
}

TEST_CASE ("Arp ends every note across loop jumps and when the transport stops")
{
    for (const bool allNotesOffAtStop : { false, true })
    {
        INFO ("all-notes-off at stop: " << (allNotesOffAtStop ? "yes" : "no"));
        ArpeggiatorProcessor arp;
        set (arp, "rate", 6.0f);       // 1/16.
        set (arp, "mode", 2.0f);       // Up-Down
        set (arp, "octaves", 2.0f);
        set (arp, "gate", 1.0f);
        set (arp, "swing", 0.4f);
        set (arp, "ratchet", 3.0f);
        set (arp, "chord", 3.0f);
        set (arp, "strum", 25.0f);
        SongTransport song;
        song.loopStart = at (0.9);
        song.loopEnd = at (2.95);
        arp.setPlayHead (&song);
        arp.prepareToPlay (sampleRate, 333);

        std::vector<Key> keys;
        chord (keys, 100, { 48, 55, 60, 64 }, true);
        std::vector<Played> out;
        const auto stop = at (8.0);
        play (arp, &song, 0, stop, keys, out, 333);

        // Stopped with the keys still down the arp runs on by itself. The
        // engine sends all-notes-off when it stops; a live player may not.
        song.playing = false;
        if (allNotesOffAtStop)
            keys.push_back ({ stop, juce::MidiMessage::allNotesOff (1) });
        else
            chord (keys, stop + at (2.0), { 48, 55, 60, 64 }, false);
        const auto before = out.size();
        play (arp, &song, stop, at (4.0), keys, out, 333);
        arp.setPlayHead (nullptr);

        if (! allNotesOffAtStop)
            CHECK (ons (std::vector<Played> (out.begin() + (std::ptrdiff_t) before, out.end())).size() > 4);
        CHECK (outstanding (out) == 0);
    }
}

TEST_CASE ("Arp runs free from the first note while the transport is stopped")
{
    // The chord arrives on a block boundary, where the old and new code
    // agree on when "now" is.
    std::vector<Key> keys;
    chord (keys, 1024, { 60, 64, 67 }, true);
    chord (keys, 33000, { 60, 64, 67 }, false);
    auto render = [&keys] (SongTransport* song)
    {
        ArpeggiatorProcessor arp;
        arp.setPlayHead (song);
        arp.prepareToPlay (sampleRate, 512);
        std::vector<Played> out;
        play (arp, song, 0, at (2.0), keys, out);
        arp.setPlayHead (nullptr);
        std::vector<std::tuple<juce::int64, int, bool>> result;
        for (const auto& event : out) result.emplace_back (event.time, event.note, event.on);
        return result;
    };

    const auto noHost = render (nullptr);
    SongTransport stopped, stoppedElsewhere, noPosition;
    stopped.playing = stoppedElsewhere.playing = false;
    stopped.position = at (2.37);
    stoppedElsewhere.position = at (7.9);
    noPosition.providePosition = false;   // playing, but without a song position
    CHECK (render (&stopped) == noHost);
    CHECK (render (&stoppedElsewhere) == noHost);
    CHECK (render (&noPosition) == noHost);

    std::vector<juce::int64> stepTimes;
    for (const auto& [time, note, isOn] : noHost)
        if (isOn) stepTimes.push_back (time);
    CHECK (stepTimes == std::vector<juce::int64> { 1024, 7024, 13024, 19024, 25024, 31024 });
}

TEST_CASE ("A new arp chord after every key is up starts from step 1")
{
    for (const bool songPlaying : { false, true })
    {
        INFO ("song playing: " << (songPlaying ? "yes" : "no"));
        {
            ArpeggiatorProcessor arp;
            SongTransport song;
            song.playing = songPlaying;
            arp.setPlayHead (&song);
            arp.prepareToPlay (sampleRate, 512);
            // Five steps, every key up, then the same chord again.
            std::vector<Key> keys;
            chord (keys, 0, { 60, 64, 67 }, true);
            chord (keys, 29000, { 60, 64, 67 }, false);
            chord (keys, 40000, { 60, 64, 67 }, true);
            chord (keys, 60000, { 60, 64, 67 }, false);
            std::vector<Played> out;
            play (arp, &song, 0, at (3.0), keys, out);
            arp.setPlayHead (nullptr);
            const auto played = ons (out);
            REQUIRE (played.size() >= 7);
            std::vector<int> notes;
            for (size_t i = 0; i < 5; ++i) notes.push_back (played[i].note);
            CHECK (notes == std::vector<int> { 60, 64, 67, 60, 64 });
            CHECK (played[5].time == 40000);
            CHECK (played[5].note == 60);
            CHECK (played[6].note == 64);
            CHECK (outstanding (out) == 0);
        }
        {
            // With Hold the released chord keeps playing; the next chord
            // played with every key up replaces it and starts from step 1.
            ArpeggiatorProcessor arp;
            set (arp, "hold", 1.0f);
            SongTransport song;
            song.playing = songPlaying;
            arp.setPlayHead (&song);
            arp.prepareToPlay (sampleRate, 512);
            std::vector<Key> keys;
            chord (keys, 0, { 60, 64, 67 }, true);
            chord (keys, 3000, { 60, 64, 67 }, false);
            chord (keys, 20000, { 62, 65, 69 }, true);
            chord (keys, 21000, { 62, 65, 69 }, false);
            std::vector<Played> out;
            play (arp, &song, 0, 34000, keys, out);
            arp.setPlayHead (nullptr);
            const auto played = ons (out);
            const auto next = std::find_if (played.begin(), played.end(),
                                            [] (const Played& step) { return step.time >= 20000; });
            REQUIRE (next != played.end());
            CHECK (next->time == 20000);
            CHECK (next->note == 62);
            REQUIRE (next + 1 != played.end());
            CHECK ((next + 1)->note == 65);
        }
    }
}

TEST_CASE ("Back-to-back clip chords each start from step 1 and keep a shared note")
{
    // PlaybackEngine sends a chord that begins where the last one ends with
    // its note-ons ahead of the old note-offs on that sample.
    for (const bool hold : { false, true })
        for (const bool songPlaying : { false, true })
        {
            INFO ("hold: " << (hold ? "on" : "off") << ", song playing: " << (songPlaying ? "yes" : "no"));
            ArpeggiatorProcessor arp;
            set (arp, "hold", hold ? 1.0f : 0.0f);
            SongTransport song;
            song.playing = songPlaying;
            arp.setPlayHead (&song);
            arp.prepareToPlay (sampleRate, 512);
            std::vector<Key> keys;
            chord (keys, 0, { 60, 64 }, true);
            chord (keys, at (1.0), { 60, 67 }, true);
            chord (keys, at (1.0), { 60, 64 }, false);
            chord (keys, at (2.0), { 60, 67 }, false);
            std::vector<Played> out;
            play (arp, &song, 0, at (1.9), keys, out);
            arp.setPlayHead (nullptr);
            std::vector<std::pair<juce::int64, int>> steps;
            for (const auto& step : ons (out)) steps.emplace_back (step.time, step.note);
            CHECK (steps == std::vector<std::pair<juce::int64, int>> {
                { 0, 60 }, { 6000, 64 }, { 12000, 60 }, { 18000, 64 },
                { 24000, 60 }, { 30000, 67 }, { 36000, 60 }, { 42000, 67 } });
        }
}

TEST_CASE ("Adding a note to a held arp chord keeps the pattern's place")
{
    for (const bool songPlaying : { false, true })
    {
        INFO ("song playing: " << (songPlaying ? "yes" : "no"));
        ArpeggiatorProcessor arp;
        SongTransport song;
        song.playing = songPlaying;
        arp.setPlayHead (&song);
        arp.prepareToPlay (sampleRate, 512);
        std::vector<Key> keys;
        chord (keys, 0, { 60, 64, 67 }, true);
        chord (keys, 20000, { 72 }, true);
        chord (keys, 40000, { 60, 64, 67, 72 }, false);
        std::vector<Played> out;
        play (arp, &song, 0, at (2.0), keys, out);
        arp.setPlayHead (nullptr);
        std::vector<std::pair<juce::int64, int>> steps;
        for (const auto& step : ons (out)) steps.emplace_back (step.time, step.note);
        // 72 joins after the fourth step; the fifth carries on to 64.
        CHECK (steps == std::vector<std::pair<juce::int64, int>> {
            { 0, 60 }, { 6000, 64 }, { 12000, 67 }, { 18000, 60 }, { 24000, 64 }, { 30000, 67 }, { 36000, 72 } });
        CHECK (outstanding (out) == 0);
    }
}

TEST_CASE ("Arp passes through non-note MIDI and triggers short intra-block notes")
{
    ArpeggiatorProcessor arp;
    arp.prepareToPlay (sampleRate, 512);

    // 1) Non-note MIDI passes through even with no notes held.
    {
        juce::AudioBuffer<float> audio (2, 512);
        audio.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 90), 10);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 20);
        midi.addEvent (juce::MidiMessage::pitchWheel (1, 12000), 30);
        arp.processBlock (audio, midi);
        bool sawMod = false, sawSustain = false, sawBend = false;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (m.isControllerOfType (1) && m.getControllerValue() == 90 && meta.samplePosition == 10) sawMod = true;
            if (m.isControllerOfType (64) && m.getControllerValue() == 127 && meta.samplePosition == 20) sawSustain = true;
            if (m.isPitchWheel() && m.getPitchWheelValue() == 12000 && meta.samplePosition == 30) sawBend = true;
        }
        CHECK (sawMod);
        CHECK (sawSustain);
        CHECK (sawBend);
    }

    // 2) Short intra-block note triggers step 1 and releases cleanly within the block.
    {
        juce::AudioBuffer<float> audio (2, 512);
        audio.clear();
        juce::MidiBuffer midi;
        midi.addEvent (on (60), 50);
        midi.addEvent (off (60), 200);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 77), 100);
        arp.processBlock (audio, midi);
        int onPos = -1, offPos = -1;
        bool sawMod = false;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (m.isNoteOn() && m.getNoteNumber() == 60) onPos = meta.samplePosition;
            if (m.isNoteOff() && m.getNoteNumber() == 60) offPos = meta.samplePosition;
            if (m.isControllerOfType (1) && m.getControllerValue() == 77) sawMod = true;
        }
        CHECK (onPos == 50);
        CHECK (offPos > onPos);
        CHECK (offPos <= 200);
        CHECK (sawMod);
    }
}
