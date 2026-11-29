#include "MusicXml.h"

#include "../model/ScoreNotation.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace dishsoap::musicxml
{
    namespace
    {
        using Tick = int64_t;

        juce::XmlElement* addText (juce::XmlElement& parent, const char* tag,
                                   const juce::String& text)
        {
            auto* child = parent.createNewChildElement (tag);
            child->addTextElement (text);
            return child;
        }

        juce::String childText (const juce::XmlElement& parent, const char* tag)
        {
            if (const auto* child = parent.getChildByName (tag))
                return child->getAllSubText().trim();
            return {};
        }

        int roundedTicks (double quarters)
        {
            return juce::jmax (1, (int) std::llround (
                quarters * (double) divisionsPerQuarter));
        }

        const char* durationType (double quarters)
        {
            switch (notation::classifyDuration (quarters).denominator)
            {
                case 1:  return "whole";
                case 2:  return "half";
                case 8:  return "eighth";
                case 16: return "16th";
                case 32: return "32nd";
                default: return "quarter";
            }
        }

        void addTypeAndDots (juce::XmlElement& note, Tick duration)
        {
            const double quarters = (double) duration / (double) divisionsPerQuarter;
            const auto classified = notation::classifyDuration (quarters);
            addText (note, "type", durationType (quarters));
            for (int dot = 0; dot < classified.dots; ++dot)
                note.createNewChildElement ("dot");
        }

        struct TickNote
        {
            Note source;
            Tick start = 0, end = 1;
        };

        struct Group
        {
            Tick start = 0, end = 1;
            int voice = 1;
            std::vector<TickNote> notes;
        };

        struct Segment
        {
            Note source;
            Tick start = 0, duration = 1;
            int voice = 1;
            bool tieStart = false, tieStop = false;
        };

        void addRest (juce::XmlElement& measure, Tick duration, int voice,
                      bool fullMeasure)
        {
            if (duration <= 0) return;
            auto* note = measure.createNewChildElement ("note");
            auto* rest = note->createNewChildElement ("rest");
            if (fullMeasure) rest->setAttribute ("measure", "yes");
            addText (*note, "duration", juce::String (duration));
            addText (*note, "voice", juce::String (voice));
            addTypeAndDots (*note, duration);
            addText (*note, "staff", "1");
        }

        void addPitch (juce::XmlElement& note, int midi)
        {
            static constexpr const char* steps[] { "C", "C", "D", "D", "E", "F",
                                                    "F", "G", "G", "A", "A", "B" };
            static constexpr int alters[] { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
            const int bounded = juce::jlimit (0, 127, midi);
            const int pitchClass = bounded % 12;
            auto* pitch = note.createNewChildElement ("pitch");
            addText (*pitch, "step", steps[pitchClass]);
            if (alters[pitchClass] != 0)
                addText (*pitch, "alter", juce::String (alters[pitchClass]));
            addText (*pitch, "octave", juce::String (bounded / 12 - 1));
        }

        void addPitchedNote (juce::XmlElement& measure, const Segment& segment,
                             bool chord)
        {
            auto* note = measure.createNewChildElement ("note");
            if (chord) note->createNewChildElement ("chord");
            addPitch (*note, segment.source.midi);
            addText (*note, "duration", juce::String (segment.duration));
            if (segment.tieStop)
            {
                auto* tie = note->createNewChildElement ("tie");
                tie->setAttribute ("type", "stop");
            }
            if (segment.tieStart)
            {
                auto* tie = note->createNewChildElement ("tie");
                tie->setAttribute ("type", "start");
            }
            auto* instrument = note->createNewChildElement ("instrument");
            instrument->setAttribute ("id", "P1-I" + juce::String (
                juce::jlimit (1, 16, segment.source.channel)));
            addText (*note, "voice", juce::String (segment.voice));
            addTypeAndDots (*note, segment.duration);
            addText (*note, "staff", segment.source.midi >= 60 ? "1" : "2");
            note->setAttribute ("dynamics", juce::String (
                juce::jlimit (0.0, 141.111,
                    (double) juce::jlimit (0.0f, 1.0f, segment.source.velocity)
                        * 127.0 / 90.0 * 100.0), 4));
            if (segment.tieStart || segment.tieStop)
            {
                auto* notations = note->createNewChildElement ("notations");
                if (segment.tieStop)
                {
                    auto* tied = notations->createNewChildElement ("tied");
                    tied->setAttribute ("type", "stop");
                }
                if (segment.tieStart)
                {
                    auto* tied = notations->createNewChildElement ("tied");
                    tied->setAttribute ("type", "start");
                }
            }
        }

        int stepSemitone (const juce::String& step)
        {
            if (step == "C") return 0;
            if (step == "D") return 2;
            if (step == "E") return 4;
            if (step == "F") return 5;
            if (step == "G") return 7;
            if (step == "A") return 9;
            if (step == "B") return 11;
            return -1000;
        }

        bool finite (double value) noexcept { return std::isfinite (value); }

        bool integerText (juce::String text, bool allowNegative = false)
        {
            text = text.trim();
            if (allowNegative && text.startsWithChar ('-')) text = text.substring (1);
            return text.isNotEmpty() && text.containsOnly ("0123456789");
        }

        struct ParsedSegment
        {
            Note note;
            juce::String voice;
            bool tieStart = false, tieStop = false;
        };

        const juce::XmlElement* findSound (const juce::XmlElement& measure)
        {
            for (auto* child = measure.getFirstChildElement(); child != nullptr;
                 child = child->getNextElement())
            {
                if (child->hasTagName ("sound")) return child;
                if (child->hasTagName ("direction"))
                    if (const auto* sound = child->getChildByName ("sound")) return sound;
            }
            return nullptr;
        }
    }

    juce::String write (const Document& document)
    {
        if (document.notes.size() > maxNotes)
            return {};
        std::vector<TickNote> valid;
        valid.reserve (document.notes.size());
        for (const auto& source : document.notes)
        {
            if (! finite (source.startQuarter)
                || ! finite (source.lengthQuarters) || ! finite ((double) source.velocity)
                || source.startQuarter < 0.0 || source.startQuarter > 1.0e7
                || source.lengthQuarters <= 0.0 || source.lengthQuarters > 1.0e7)
                return {};
            TickNote note;
            note.source = source;
            note.source.midi = juce::jlimit (0, 127, note.source.midi);
            note.source.channel = juce::jlimit (1, 16, note.source.channel);
            note.source.velocity = juce::jlimit (0.0f, 1.0f, note.source.velocity);
            note.start = (Tick) std::llround (source.startQuarter * divisionsPerQuarter);
            note.end = note.start + roundedTicks (source.lengthQuarters);
            valid.push_back (note);
        }
        std::sort (valid.begin(), valid.end(), [] (const TickNote& a, const TickNote& b)
        {
            if (a.start != b.start) return a.start < b.start;
            if (a.end != b.end) return a.end < b.end;
            return a.source.midi < b.source.midi;
        });

        std::vector<Group> groups;
        for (const auto& note : valid)
        {
            if (groups.empty() || groups.back().start != note.start || groups.back().end != note.end)
                groups.push_back ({ note.start, note.end, 1, {} });
            groups.back().notes.push_back (note);
        }
        std::vector<Tick> voiceEnds;
        for (auto& group : groups)
        {
            int voice = 0;
            while (voice < (int) voiceEnds.size() && voiceEnds[(size_t) voice] > group.start)
                ++voice;
            if (voice == (int) voiceEnds.size()) voiceEnds.push_back (0);
            voiceEnds[(size_t) voice] = group.end;
            group.voice = voice + 1;
        }

        const int numerator = juce::jlimit (1, 32, document.numerator);
        const int denominator = document.denominator == 1 || document.denominator == 2
                             || document.denominator == 4 || document.denominator == 8
                             || document.denominator == 16 || document.denominator == 32
            ? document.denominator : 4;
        const Tick measureTicks = juce::jmax<Tick> (1, (Tick) std::llround (
            notation::measureQuarters (numerator, denominator) * divisionsPerQuarter));
        Tick maxEnd = measureTicks;
        for (const auto& note : valid) maxEnd = juce::jmax (maxEnd, note.end);
        const Tick rawMeasureCount = (maxEnd + measureTicks - 1) / measureTicks;
        if (rawMeasureCount > maxMeasures)
            return {};
        const int measureCount = juce::jmax (1, (int) rawMeasureCount);
        std::vector<std::vector<Segment>> measures ((size_t) measureCount);
        for (const auto& group : groups)
            for (const auto& note : group.notes)
            {
                Tick position = note.start;
                while (position < note.end)
                {
                    const int measureIndex = (int) juce::jlimit<Tick> (
                        0, measureCount - 1, position / measureTicks);
                    const Tick boundary = (Tick) (measureIndex + 1) * measureTicks;
                    const Tick segmentEnd = juce::jmin (note.end, boundary);
                    measures[(size_t) measureIndex].push_back ({ note.source,
                        position - (Tick) measureIndex * measureTicks,
                        segmentEnd - position, group.voice,
                        segmentEnd < note.end, position > note.start });
                    position = segmentEnd;
                    if (measureIndex == measureCount - 1 && position < note.end) break;
                }
            }

        juce::XmlElement root ("score-partwise");
        root.setAttribute ("version", "4.0");
        addText (root, "movement-title", document.title.trim().isNotEmpty()
            ? document.title.trim() : juce::String ("MIDI part"));
        auto* identification = root.createNewChildElement ("identification");
        auto* encoding = identification->createNewChildElement ("encoding");
        addText (*encoding, "software", "Dish Soap");
        auto* partList = root.createNewChildElement ("part-list");
        auto* scorePart = partList->createNewChildElement ("score-part");
        scorePart->setAttribute ("id", "P1");
        addText (*scorePart, "part-name", document.title.trim().isNotEmpty()
            ? document.title.trim() : juce::String ("MIDI part"));
        for (int channel = 1; channel <= 16; ++channel)
        {
            const auto id = "P1-I" + juce::String (channel);
            auto* scoreInstrument = scorePart->createNewChildElement ("score-instrument");
            scoreInstrument->setAttribute ("id", id);
            addText (*scoreInstrument, "instrument-name", "MIDI channel " + juce::String (channel));
        }
        for (int channel = 1; channel <= 16; ++channel)
        {
            const auto id = "P1-I" + juce::String (channel);
            auto* midiInstrument = scorePart->createNewChildElement ("midi-instrument");
            midiInstrument->setAttribute ("id", id);
            addText (*midiInstrument, "midi-channel", juce::String (channel));
        }

        auto* part = root.createNewChildElement ("part");
        part->setAttribute ("id", "P1");
        for (int measureIndex = 0; measureIndex < measureCount; ++measureIndex)
        {
            auto* measure = part->createNewChildElement ("measure");
            measure->setAttribute ("number", measureIndex + 1);
            if (measureIndex == 0)
            {
                auto* attributes = measure->createNewChildElement ("attributes");
                addText (*attributes, "divisions", juce::String (divisionsPerQuarter));
                auto* key = attributes->createNewChildElement ("key");
                addText (*key, "fifths", "0");
                auto* time = attributes->createNewChildElement ("time");
                addText (*time, "beats", juce::String (numerator));
                addText (*time, "beat-type", juce::String (denominator));
                addText (*attributes, "staves", "2");
                auto* treble = attributes->createNewChildElement ("clef");
                treble->setAttribute ("number", 1);
                addText (*treble, "sign", "G");
                addText (*treble, "line", "2");
                auto* bass = attributes->createNewChildElement ("clef");
                bass->setAttribute ("number", 2);
                addText (*bass, "sign", "F");
                addText (*bass, "line", "4");
                auto* sound = measure->createNewChildElement ("sound");
                sound->setAttribute ("tempo", juce::String (
                    juce::jlimit (20.0, 300.0, document.bpm), 6));
            }

            auto& segments = measures[(size_t) measureIndex];
            if (segments.empty())
            {
                addRest (*measure, measureTicks, 1, true);
                continue;
            }
            std::sort (segments.begin(), segments.end(), [] (const Segment& a, const Segment& b)
            {
                if (a.voice != b.voice) return a.voice < b.voice;
                if (a.start != b.start) return a.start < b.start;
                if (a.duration != b.duration) return a.duration < b.duration;
                return a.source.midi < b.source.midi;
            });
            std::set<int> voices;
            for (const auto& segment : segments) voices.insert (segment.voice);
            bool firstVoice = true;
            for (const int voice : voices)
            {
                if (! firstVoice)
                {
                    auto* backup = measure->createNewChildElement ("backup");
                    addText (*backup, "duration", juce::String (measureTicks));
                }
                firstVoice = false;
                Tick cursor = 0, groupStart = -1, groupDuration = -1;
                for (const auto& segment : segments)
                {
                    if (segment.voice != voice) continue;
                    const bool chord = segment.start == groupStart
                                    && segment.duration == groupDuration;
                    if (! chord && segment.start > cursor)
                        addRest (*measure, segment.start - cursor, voice, false);
                    addPitchedNote (*measure, segment, chord);
                    if (! chord)
                    {
                        groupStart = segment.start;
                        groupDuration = segment.duration;
                        cursor = segment.start + segment.duration;
                    }
                }
                if (cursor < measureTicks)
                    addRest (*measure, measureTicks - cursor, voice, false);
            }
        }
        return root.toString();
    }

    ParseResult parse (const juce::String& xmlText)
    {
        ParseResult result;
        if ((size_t) xmlText.getNumBytesAsUTF8() > maxXmlBytes)
        {
            result.error = "MusicXML exceeds the 16 MiB safety limit.";
            return result;
        }
        auto root = juce::XmlDocument::parse (xmlText);
        if (root == nullptr || ! root->hasTagName ("score-partwise"))
        {
            result.error = "Expected a partwise MusicXML score.";
            return result;
        }

        result.document.title = childText (*root, "movement-title");
        std::map<juce::String, int> instrumentChannels;
        if (const auto* partList = root->getChildByName ("part-list"))
            if (const auto* scorePart = partList->getChildByName ("score-part"))
            {
                if (result.document.title.isEmpty())
                    result.document.title = childText (*scorePart, "part-name");
                for (auto* child = scorePart->getFirstChildElement(); child != nullptr;
                     child = child->getNextElement())
                    if (child->hasTagName ("midi-instrument"))
                        instrumentChannels[child->getStringAttribute ("id")] = juce::jlimit (
                            1, 16, childText (*child, "midi-channel").getIntValue());
            }
        if (result.document.title.isEmpty()) result.document.title = "Imported score";

        const auto* part = root->getChildByName ("part");
        if (part == nullptr)
        {
            result.error = "MusicXML contains no part to import.";
            return result;
        }

        int divisions = 1, numerator = 4, denominator = 4, measureCount = 0;
        bool signatureSet = false;
        double measureBaseQuarter = 0.0;
        std::vector<ParsedSegment> segments;
        for (auto* measure = part->getFirstChildElement(); measure != nullptr;
             measure = measure->getNextElement())
        {
            if (! measure->hasTagName ("measure")) continue;
            if (++measureCount > maxMeasures)
            {
                result.error = "MusicXML exceeds the 10,000-measure safety limit.";
                return result;
            }
            int64_t cursor = 0, maxCursor = 0, lastNoteStart = 0;
            for (auto* element = measure->getFirstChildElement(); element != nullptr;
                 element = element->getNextElement())
            {
                if (element->hasTagName ("attributes"))
                {
                    if (const auto* div = element->getChildByName ("divisions"))
                    {
                        const auto divisionsText = div->getAllSubText().trim();
                        divisions = divisionsText.getIntValue();
                        if (! integerText (divisionsText)
                            || divisions < 1 || divisions > 16383)
                        {
                            result.error = "MusicXML divisions must be between 1 and 16,383.";
                            return result;
                        }
                    }
                    if (const auto* time = element->getChildByName ("time"))
                    {
                        const auto beatsText = childText (*time, "beats");
                        const auto beatTypeText = childText (*time, "beat-type");
                        if (! integerText (beatsText) || ! integerText (beatTypeText))
                        {
                            result.error = "Composite MusicXML time signatures are not supported yet.";
                            return result;
                        }
                        const int nextNum = beatsText.getIntValue();
                        const int nextDen = beatTypeText.getIntValue();
                        if (nextNum < 1 || nextNum > 32 || (nextDen != 1 && nextDen != 2
                            && nextDen != 4 && nextDen != 8 && nextDen != 16 && nextDen != 32))
                        {
                            result.error = "MusicXML contains an unsupported time signature.";
                            return result;
                        }
                        if (signatureSet && (nextNum != numerator || nextDen != denominator))
                        {
                            result.error = "Meter changes are not supported by clip-level MusicXML import yet.";
                            return result;
                        }
                        numerator = nextNum;
                        denominator = nextDen;
                        signatureSet = true;
                    }
                    continue;
                }
                if (element->hasTagName ("backup") || element->hasTagName ("forward"))
                {
                    const auto durationText = childText (*element, "duration");
                    const int amount = durationText.getIntValue();
                    if (! integerText (durationText) || amount <= 0)
                    {
                        result.error = "MusicXML backup/forward duration must be positive.";
                        return result;
                    }
                    cursor += element->hasTagName ("backup") ? -amount : amount;
                    if (cursor < 0)
                    {
                        result.error = "MusicXML moves before the start of a measure.";
                        return result;
                    }
                    maxCursor = juce::jmax (maxCursor, cursor);
                    continue;
                }
                if (! element->hasTagName ("note")) continue;
                if (element->getChildByName ("grace") != nullptr) continue;
                const auto durationText = childText (*element, "duration");
                const int duration = durationText.getIntValue();
                if (! integerText (durationText) || duration <= 0)
                {
                    result.error = "MusicXML note duration must be positive.";
                    return result;
                }
                const bool chord = element->getChildByName ("chord") != nullptr;
                const int64_t start = chord ? lastNoteStart : cursor;
                if (! chord) lastNoteStart = cursor;
                if (element->getChildByName ("rest") == nullptr)
                {
                    const auto* pitch = element->getChildByName ("pitch");
                    if (pitch != nullptr)
                    {
                        const int base = stepSemitone (childText (*pitch, "step").toUpperCase());
                        const auto octaveText = childText (*pitch, "octave");
                        const double alterValue = childText (*pitch, "alter").isEmpty()
                            ? 0.0 : childText (*pitch, "alter").getDoubleValue();
                        if (base < 0 || ! integerText (octaveText, true) || ! finite (alterValue)
                            || std::abs (alterValue - std::round (alterValue)) > 1.0e-6)
                        {
                            result.error = "Microtonal or malformed MusicXML pitch is not supported yet.";
                            return result;
                        }
                        const int octave = octaveText.getIntValue();
                        const int midi = (octave + 1) * 12 + base + (int) std::round (alterValue);
                        if (midi < 0 || midi > 127)
                        {
                            result.error = "MusicXML pitch falls outside MIDI note range 0-127.";
                            return result;
                        }
                        ParsedSegment segment;
                        segment.note.midi = midi;
                        segment.note.startQuarter = measureBaseQuarter + (double) start / divisions;
                        segment.note.lengthQuarters = (double) duration / divisions;
                        segment.note.velocity = 0.8f;
                        if (element->hasAttribute ("dynamics"))
                            segment.note.velocity = (float) juce::jlimit (0.0, 1.0,
                                element->getDoubleAttribute ("dynamics") * 0.01 * 90.0 / 127.0);
                        segment.note.channel = 1;
                        if (const auto* instrument = element->getChildByName ("instrument"))
                            if (const auto found = instrumentChannels.find (
                                    instrument->getStringAttribute ("id"));
                                found != instrumentChannels.end())
                                segment.note.channel = found->second;
                        segment.voice = childText (*element, "voice");
                        if (segment.voice.isEmpty()) segment.voice = "1";
                        for (auto* tie = element->getFirstChildElement(); tie != nullptr;
                             tie = tie->getNextElement())
                            if (tie->hasTagName ("tie"))
                            {
                                segment.tieStart = segment.tieStart
                                    || tie->getStringAttribute ("type") == "start";
                                segment.tieStop = segment.tieStop
                                    || tie->getStringAttribute ("type") == "stop";
                            }
                        segments.push_back (std::move (segment));
                        if (segments.size() > maxNotes * 4u)
                        {
                            result.error = "MusicXML contains too many note segments.";
                            return result;
                        }
                    }
                }
                if (! chord) cursor += duration;
                maxCursor = juce::jmax (maxCursor, cursor);
            }

            if (measureCount == 1)
                if (const auto* sound = findSound (*measure); sound != nullptr
                    && sound->hasAttribute ("tempo"))
                {
                    const double tempo = sound->getDoubleAttribute ("tempo", 120.0);
                    if (finite (tempo))
                        result.document.bpm = juce::jlimit (20.0, 300.0, tempo);
                }
            const double expected = notation::measureQuarters (numerator, denominator);
            const double actual = (double) maxCursor / divisions;
            measureBaseQuarter += measure->getBoolAttribute ("implicit", false)
                ? actual : juce::jmax (expected, actual);
        }

        std::sort (segments.begin(), segments.end(), [] (const ParsedSegment& a,
                                                          const ParsedSegment& b)
        {
            if (! juce::approximatelyEqual (a.note.startQuarter, b.note.startQuarter))
                return a.note.startQuarter < b.note.startQuarter;
            if (a.voice != b.voice) return a.voice < b.voice;
            if (a.note.midi != b.note.midi) return a.note.midi < b.note.midi;
            return a.note.channel < b.note.channel;
        });
        std::map<juce::String, size_t> pendingTies;
        for (const auto& segment : segments)
        {
            const auto key = segment.voice + ":" + juce::String (segment.note.midi)
                           + ":" + juce::String (segment.note.channel);
            bool merged = false;
            if (segment.tieStop)
                if (const auto found = pendingTies.find (key); found != pendingTies.end())
                {
                    auto& prior = result.document.notes[found->second];
                    const double end = prior.startQuarter + prior.lengthQuarters;
                    if (std::abs (end - segment.note.startQuarter) <= 1.0 / divisionsPerQuarter)
                    {
                        prior.lengthQuarters += segment.note.lengthQuarters;
                        merged = true;
                        if (! segment.tieStart) pendingTies.erase (found);
                    }
                }
            if (! merged)
            {
                if (result.document.notes.size() >= maxNotes)
                {
                    result.error = "MusicXML exceeds the 500,000-note safety limit.";
                    return result;
                }
                result.document.notes.push_back (segment.note);
                if (segment.tieStart) pendingTies[key] = result.document.notes.size() - 1;
            }
        }
        result.document.numerator = numerator;
        result.document.denominator = denominator;
        return result;
    }
}
