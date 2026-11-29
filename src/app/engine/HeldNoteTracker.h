#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <bitset>

namespace dishsoap
{
    // The notes a host has sent into one instrument and not yet ended, per
    // MIDI channel. The engine updates it with every buffer it feeds the
    // instrument (after MIDI effects), so whenever the instrument must be
    // silenced - transport stop, panic, bypass, a change in the MIDI-effect
    // chain in front of it - the host can end exactly the notes it started,
    // on the channels it started them, instead of trusting the instrument to
    // honour an all-notes-off (many plug-ins ignore it, and a channel-1
    // all-notes-off never reached notes on other channels).
    //
    // Real-time safe: fixed storage, no allocation, no locks.
    class HeldNoteTracker
    {
    public:
        // Fold one buffer of events, in order, into the held set.
        void observe (const juce::MidiBuffer& midi) noexcept
        {
            for (const auto metadata : midi)
                observe (metadata.getMessage());
        }

        void observe (const juce::MidiMessage& message) noexcept
        {
            const int channel = message.getChannel() - 1;
            if (channel < 0 || channel >= 16)
                return;
            if (message.isNoteOn())
            {
                held[(size_t) channel].set ((size_t) message.getNoteNumber());
                anyHeld = true;
            }
            else if (message.isNoteOff())
                held[(size_t) channel].reset ((size_t) message.getNoteNumber());
            else if (message.isAllNotesOff() || message.isAllSoundOff())
                held[(size_t) channel].reset();
            else if (message.isSustainPedalOn())   { sustain.set ((size_t) channel);   anyHeld = true; }
            else if (message.isSustainPedalOff())    sustain.reset ((size_t) channel);
            else if (message.isSostenutoPedalOn())   { sostenuto.set ((size_t) channel); anyHeld = true; }
            else if (message.isSostenutoPedalOff())  sostenuto.reset ((size_t) channel);
        }

        bool any() const noexcept
        {
            if (! anyHeld)
                return false;
            if (sustain.any() || sostenuto.any())
                return true;
            for (const auto& channel : held)
                if (channel.any())
                    return true;
            return false;
        }

        bool isHeld (int channel, int note) const noexcept
        {
            return channel >= 1 && channel <= 16 && note >= 0 && note < 128
                && held[(size_t) (channel - 1)].test ((size_t) note);
        }

        // Append a note-off for every held note at `samplePosition` and lift
        // any sustain / sostenuto pedal that is down (a held pedal keeps
        // released notes sounding), then forget them all.
        void releaseAll (juce::MidiBuffer& output, int samplePosition) noexcept
        {
            for (int channel = 0; channel < 16; ++channel)
            {
                auto& notes = held[(size_t) channel];
                for (int note = 0; note < 128 && notes.any(); ++note)
                    if (notes.test ((size_t) note))
                    {
                        output.addEvent (juce::MidiMessage::noteOff (channel + 1, note), samplePosition);
                        notes.reset ((size_t) note);
                    }
                if (sustain.test ((size_t) channel))
                    output.addEvent (juce::MidiMessage::controllerEvent (channel + 1, 64, 0), samplePosition);
                if (sostenuto.test ((size_t) channel))
                    output.addEvent (juce::MidiMessage::controllerEvent (channel + 1, 66, 0), samplePosition);
            }
            sustain.reset();
            sostenuto.reset();
            anyHeld = false;
        }

        void clear() noexcept
        {
            for (auto& channel : held)
                channel.reset();
            sustain.reset();
            sostenuto.reset();
            anyHeld = false;
        }

    private:
        std::array<std::bitset<128>, 16> held {};
        std::bitset<16> sustain, sostenuto;   // pedal down, per channel
        bool anyHeld = false;   // cheap early-out for the common "nothing held" case
    };
}
