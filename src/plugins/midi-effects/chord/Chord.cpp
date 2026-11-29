#include "Chord.h"
#include "ChordEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout ChordProcessor::layout()
    {
        APVTS::ParameterLayout result;
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "quality", 1 }, "Chord",
            juce::StringArray { "Major", "Minor", "Power", "Sus 2", "Sus 4",
                                "Major 7", "Minor 7", "Dominant 7", "Diminished", "Octaves" }, 0));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "inversion", 1 }, "Inversion", 0, 3, 0));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "spread", 1 }, "Spread", 0, 2, 0));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "transpose", 1 }, "Transpose", -24, 24, 0));
        result.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "strum", 1 }, "Strum",
            juce::NormalisableRange<float> (-60.0f, 60.0f, 1.0f), 0.0f));
        result.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "falloff", 1 }, "Velocity Falloff",
            juce::NormalisableRange<float> (0.0f, 0.6f, 0.01f), 0.08f));
        return result;
    }

    ChordProcessor::ChordProcessor()
        : PluginBase ("Dish Soap Chord", layout(), Kind::midiEffect)
    {
        qualityParam = apvts.getRawParameterValue ("quality");
        inversionParam = apvts.getRawParameterValue ("inversion");
        spreadParam = apvts.getRawParameterValue ("spread");
        transposeParam = apvts.getRawParameterValue ("transpose");
        strumParam = apvts.getRawParameterValue ("strum");
        falloffParam = apvts.getRawParameterValue ("falloff");
        factoryPresets = {
            { "Init Major Triad", {} },
            { "Minor Triad", { { "quality", 1.0f } } },
            { "Power Chord", { { "quality", 2.0f }, { "spread", 1.0f }, { "falloff", 0.04f } } },
            { "Open Sus 2", { { "quality", 3.0f }, { "spread", 1.0f }, { "strum", 14.0f } } },
            { "Open Sus 4", { { "quality", 4.0f }, { "spread", 1.0f }, { "strum", -14.0f } } },
            { "Dream Major 7", { { "quality", 5.0f }, { "inversion", 1.0f }, { "spread", 1.0f }, { "strum", 20.0f } } },
            { "Velvet Minor 7", { { "quality", 6.0f }, { "inversion", 1.0f }, { "strum", 12.0f } } },
            { "Funk Dominant", { { "quality", 7.0f }, { "inversion", 2.0f }, { "falloff", 0.16f } } },
            { "Tense Diminished", { { "quality", 8.0f }, { "spread", 1.0f } } },
            { "Wide Octaves", { { "quality", 9.0f }, { "spread", 2.0f }, { "strum", 9.0f } } }
        };
    }

    juce::AudioProcessorEditor* ChordProcessor::createEditor() { return new ChordEditor (*this); }

    void ChordProcessor::prepareToPlay (double rate, int)
    {
        hostRate = rate;
        sampleCounter = 0;
        nextToken = 1;
        active = {};
        noteOwners = {};
        scheduler.reset();
        scheduledScratch.ensureSize (2048);
        uiVoiceCount.store (0);
        keysChanged = false;
        publishKeys();
    }

    // Display only: which keys are held coming in and which notes are
    // sounding going out, gathered from the state the chords already keep.
    void ChordProcessor::publishKeys() noexcept
    {
        std::array<std::uint64_t, 2> played {}, sent {};
        for (size_t channel = 0; channel < active.size(); ++channel)
            for (size_t note = 0; note < 128; ++note)
            {
                const auto bit = std::uint64_t (1) << (note & 63);
                if (active[channel][note].active)   played[note >> 6] |= bit;
                if (noteOwners[channel][note] > 0)  sent[note >> 6] |= bit;
            }
        for (size_t word = 0; word < 2; ++word)
        {
            uiPlayedKeys[word].store (played[word], std::memory_order_relaxed);
            uiSentKeys[word].store (sent[word], std::memory_order_relaxed);
        }
    }

    int ChordProcessor::buildIntervals (int quality, std::array<int, 6>& out) noexcept
    {
        static constexpr int intervals[][4] = {
            { 0, 4, 7, -1 }, { 0, 3, 7, -1 }, { 0, 7, 12, -1 },
            { 0, 2, 7, -1 }, { 0, 5, 7, -1 }, { 0, 4, 7, 11 },
            { 0, 3, 7, 10 }, { 0, 4, 7, 10 }, { 0, 3, 6, 9 },
            { 0, 12, 24, -1 }
        };
        quality = juce::jlimit (0, 9, quality);
        int count = 0;
        for (const int interval : intervals[quality])
            if (interval >= 0) out[(size_t) count++] = interval;
        return count;
    }

    void ChordProcessor::startVoice (const juce::MidiMessage& message, int at,
                                     juce::MidiBuffer& output)
    {
        auto& owners = noteOwners[(size_t) (message.getChannel() - 1)][(size_t) message.getNoteNumber()];
        // Two held chords can share a pitch (C major and A minor both hold C
        // and E). Sending a second note-on without a note-off left one voice
        // ringing in the instrument after both chords were released, because
        // only the last owner sends the note-off. Re-strike instead.
        if (owners > 0)
            output.addEvent (juce::MidiMessage::noteOff (message.getChannel(), message.getNoteNumber()), at);
        output.addEvent (message, at);
        ++owners;
        uiSentVelocity[(size_t) message.getNoteNumber()].store (message.getVelocity(), std::memory_order_relaxed);
        keysChanged = true;
    }

    void ChordProcessor::markScheduledOn (const juce::MidiMessage& message, std::uint32_t token,
                                          int at, juce::MidiBuffer& output)
    {
        if (! message.isNoteOn())
        {
            output.addEvent (message, at);
            return;
        }
        const int channel = message.getChannel() - 1;
        for (auto& chord : active[(size_t) channel])
            if (chord.active && chord.token == token)
                for (int voice = 0; voice < chord.count; ++voice)
                    if (chord.voices[(size_t) voice].note == message.getNoteNumber()
                        && ! chord.voices[(size_t) voice].sounding)
                    {
                        chord.voices[(size_t) voice].sounding = true;
                        startVoice (message, at, output);
                        return;
                    }
    }

    void ChordProcessor::releaseChord (int channel, int inputNote, int at,
                                       juce::MidiBuffer& output)
    {
        auto& chord = active[(size_t) (channel - 1)][(size_t) inputNote];
        if (! chord.active) return;
        keysChanged = true;
        scheduler.cancelToken (chord.token);
        for (int voice = 0; voice < chord.count; ++voice)
        {
            auto& item = chord.voices[(size_t) voice];
            if (! item.sounding || item.note < 0) continue;
            auto& owners = noteOwners[(size_t) (channel - 1)][(size_t) item.note];
            owners = juce::jmax (0, owners - 1);
            if (owners == 0)
                output.addEvent (juce::MidiMessage::noteOff (channel, item.note), at);
        }
        chord = {};
    }

    void ChordProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ignoreUnused (buffer);
        constexpr int maxInputEvents = 512;
        struct Input { juce::MidiMessage message; int offset = 0; };
        std::array<Input, maxInputEvents> input {};
        int inputCount = 0;
        for (const auto metadata : midi)
            if (inputCount < maxInputEvents)
                input[(size_t) inputCount++] = { metadata.getMessage(), metadata.samplePosition };
        midi.clear();

        const int quality = (int) qualityParam->load();
        const int inversion = juce::jlimit (0, 3, (int) inversionParam->load());
        const int spread = juce::jlimit (0, 2, (int) spreadParam->load());
        const int transpose = juce::jlimit (-24, 24, (int) transposeParam->load());
        const float strumMs = juce::jlimit (-60.0f, 60.0f, strumParam->load());
        const float falloff = juce::jlimit (0.0f, 0.6f, falloffParam->load());

        // Strummed notes come due from the scheduler. Its own copy goes to a
        // scratch buffer that is discarded; the callback decides what reaches
        // the output, so a pitch another chord holds is re-struck, not doubled.
        auto emit = [this, &midi] (int first, int end)
        {
            scheduledScratch.clear();
            scheduler.emitRange (sampleCounter, first, end, scheduledScratch,
                [this, &midi] (const juce::MidiMessage& message, std::uint32_t token, int offset)
                { markScheduledOn (message, token, offset, midi); });
        };

        int cursor = 0;
        for (int eventIndex = 0; eventIndex < inputCount; ++eventIndex)
        {
            const auto& event = input[(size_t) eventIndex];
            const int at = juce::jlimit (0, juce::jmax (0, buffer.getNumSamples() - 1), event.offset);
            emit (cursor, at);
            cursor = at;
            const auto& message = event.message;
            if (message.isNoteOn())
            {
                const int channel = message.getChannel();
                const int root = message.getNoteNumber();
                releaseChord (channel, root, at, midi);
                auto& chord = active[(size_t) (channel - 1)][(size_t) root];
                chord.active = true;
                chord.token = nextToken++;
                if (nextToken == 0) nextToken = 1;
                std::array<int, 6> intervals {};
                chord.count = buildIntervals (quality, intervals);
                const int appliedInversion = juce::jmin (inversion, chord.count - 1);
                for (int i = 0; i < appliedInversion; ++i) intervals[(size_t) i] += 12;
                std::sort (intervals.begin(), intervals.begin() + chord.count);
                if (spread > 0 && chord.count >= 3) intervals[1] += 12 * spread;
                if (spread > 1 && chord.count >= 4) intervals[2] += 12;
                std::sort (intervals.begin(), intervals.begin() + chord.count);

                const bool reverse = strumMs < 0.0f;
                for (int order = 0; order < chord.count; ++order)
                {
                    const int voice = reverse ? chord.count - 1 - order : order;
                    const int note = juce::jlimit (0, 127, root + transpose + intervals[(size_t) voice]);
                    const float velocity = juce::jlimit (1.0f / 127.0f, 1.0f,
                        message.getFloatVelocity() * (1.0f - falloff * (float) order));
                    chord.voices[(size_t) voice].note = note;
                    const auto delay = (std::int64_t) std::llround (
                        std::abs (strumMs) * 0.001 * hostRate * (double) order);
                    const auto noteOn = juce::MidiMessage::noteOn (channel, note, velocity);
                    if (! scheduler.schedule (noteOn, sampleCounter + at + delay, chord.token))
                    {
                        chord.voices[(size_t) voice].sounding = true;
                        startVoice (noteOn, at, midi);
                    }
                    uiNotes[(size_t) voice].store (note, std::memory_order_relaxed);
                }
                uiRoot.store (root, std::memory_order_relaxed);
                uiVoiceCount.store (chord.count, std::memory_order_relaxed);
                uiPulse.fetch_add (1, std::memory_order_relaxed);
                uiPlayedVelocity[(size_t) root].store (message.getVelocity(), std::memory_order_relaxed);
                keysChanged = true;
            }
            else if (message.isNoteOff())
                releaseChord (message.getChannel(), message.getNoteNumber(), at, midi);
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                for (int channel = 1; channel <= 16; ++channel)
                    for (int note = 0; note < 128; ++note)
                        releaseChord (channel, note, at, midi);
                midi.addEvent (message, at);
            }
            else
                midi.addEvent (message, at);
        }
        emit (cursor, buffer.getNumSamples());
        sampleCounter += buffer.getNumSamples();
        if (keysChanged)
        {
            publishKeys();
            keysChanged = false;
        }
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ChordProcessor();
}
#endif
