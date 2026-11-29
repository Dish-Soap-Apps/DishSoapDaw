#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <algorithm>

namespace dishsoap::dsp
{
    struct ChannelExpressionState
    {
        float pitchBend = 0.0f;       // bipolar, centre = 0
        float bendRangeSemitones = 2.0f;
        float modWheel = 0.0f;        // CC1, unipolar
        float pressure = 0.0f;        // channel pressure, unipolar
        float timbre = 0.0f;          // CC74 / MPE slide, unipolar
    };

    // JUCE sends controllers only to active voices. Keeping the latest values
    // per channel here also gives a newly started voice the expression already
    // held on its channel. In MPE, every member channel therefore behaves as a
    // per-note pitch/pressure/timbre lane without a separate synthesis path.
    class ExpressiveSynthesiser : public juce::Synthesiser
    {
    public:
        ExpressiveSynthesiser() { setMinimumRenderingSubdivisionSize (1, true); }

        void handleMidiEvent (const juce::MidiMessage& message) override
        {
            if (message.isAllSoundOff())
                allNotesOff (message.getChannel(), false);
            else if (message.isAllNotesOff())
            {
                // CC123 is equivalent to releasing the keys, including sustain.
                for (int note = 0; note < 128; ++note)
                    noteOff (message.getChannel(), note, 0.0f, true);
            }
            else
                juce::Synthesiser::handleMidiEvent (message);
        }

        void noteOn (int midiChannel, int midiNoteNumber, float velocity) override
        {
            startingChannel = midiChannel;
            juce::Synthesiser::noteOn (midiChannel, midiNoteNumber, velocity);
            startingChannel = 0;
        }

        int channelForStartingVoice() const noexcept { return startingChannel; }

        const ChannelExpressionState& expressionForChannel (int midiChannel) const noexcept
        {
            return channels[(size_t) std::clamp (midiChannel - 1, 0, 15)];
        }

        void handlePitchWheel (int midiChannel, int wheelValue) override
        {
            if (midiChannel > 0 && midiChannel <= 16)
                channels[(size_t) (midiChannel - 1)].pitchBend = normalizePitchWheel (wheelValue);
            juce::Synthesiser::handlePitchWheel (midiChannel, wheelValue);
        }

        void handleController (int midiChannel, int controller, int value) override
        {
            if (midiChannel > 0 && midiChannel <= 16)
            {
                auto& state = channels[(size_t) (midiChannel - 1)];
                if (controller == 1)       state.modWheel = normalize7Bit (value);
                else if (controller == 74) state.timbre = normalize7Bit (value);
                else if (controller == 101) rpnMsb[(size_t) (midiChannel - 1)] = value;
                else if (controller == 100) rpnLsb[(size_t) (midiChannel - 1)] = value;
                else if (controller == 6
                         && rpnMsb[(size_t) (midiChannel - 1)] == 0
                         && rpnLsb[(size_t) (midiChannel - 1)] == 0)
                    state.bendRangeSemitones = (float) std::clamp (value, 1, 96);
                else if (controller == 121)
                {
                    state.pitchBend = 0.0f;
                    state.bendRangeSemitones = 2.0f;
                    state.modWheel = 0.0f;
                    state.pressure = 0.0f;
                    state.timbre = 0.0f;
                    rpnMsb[(size_t) (midiChannel - 1)] = 127;
                    rpnLsb[(size_t) (midiChannel - 1)] = 127;
                }
            }
            juce::Synthesiser::handleController (midiChannel, controller, value);
        }

        void handleChannelPressure (int midiChannel, int value) override
        {
            if (midiChannel > 0 && midiChannel <= 16)
                channels[(size_t) (midiChannel - 1)].pressure = normalize7Bit (value);
            juce::Synthesiser::handleChannelPressure (midiChannel, value);
        }

        static float normalizePitchWheel (int value) noexcept
        {
            return std::clamp (((float) value - 8192.0f) / 8192.0f, -1.0f, 1.0f);
        }

        static float normalize7Bit (int value) noexcept
        {
            return (float) std::clamp (value, 0, 127) / 127.0f;
        }

    private:
        std::array<ChannelExpressionState, 16> channels {};
        std::array<int, 16> rpnMsb { 127, 127, 127, 127, 127, 127, 127, 127,
                                     127, 127, 127, 127, 127, 127, 127, 127 };
        std::array<int, 16> rpnLsb { 127, 127, 127, 127, 127, 127, 127, 127,
                                     127, 127, 127, 127, 127, 127, 127, 127 };
        int startingChannel = 0;
    };

    // Per-voice copy of the channel state. The optional note-specific setters
    // are the stable contract for a future JUCE MPE adapter: the oscillator and
    // matrix code below this type will not need to change when that adapter lands.
    struct VoiceExpressionState
    {
        void startNote (const ChannelExpressionState& channel, int) noexcept
        {
            channelState = channel;
            notePitchBend = 0.0f;
            notePressure = 0.0f;
            noteTimbre = -1.0f;
        }

        void pitchWheelMoved (int value) noexcept
        {
            channelState.pitchBend = ExpressiveSynthesiser::normalizePitchWheel (value);
        }

        void controllerMoved (int controller, int value) noexcept
        {
            if (controller == 1)       channelState.modWheel = ExpressiveSynthesiser::normalize7Bit (value);
            else if (controller == 74) channelState.timbre = ExpressiveSynthesiser::normalize7Bit (value);
            else if (controller == 121)
            {
                channelState.pitchBend = 0.0f;
                channelState.bendRangeSemitones = 2.0f;
                channelState.modWheel = 0.0f;
                channelState.pressure = 0.0f;
                channelState.timbre = 0.0f;
                notePressure = 0.0f;
                noteTimbre = -1.0f;
            }
        }

        void aftertouchChanged (int value) noexcept
        {
            notePressure = ExpressiveSynthesiser::normalize7Bit (value);
        }

        void channelPressureChanged (int value) noexcept
        {
            channelState.pressure = ExpressiveSynthesiser::normalize7Bit (value);
        }

        void setPerNoteExpression (float pitchBend, float pressure, float timbre) noexcept
        {
            notePitchBend = std::clamp (pitchBend, -1.0f, 1.0f);
            notePressure = std::clamp (pressure, 0.0f, 1.0f);
            noteTimbre = std::clamp (timbre, 0.0f, 1.0f);
        }

        float pitchBendSemitones() const noexcept
        {
            return std::clamp (channelState.pitchBend + notePitchBend, -1.0f, 1.0f)
                 * channelState.bendRangeSemitones;
        }
        float modWheel() const noexcept { return channelState.modWheel; }
        float pressure() const noexcept { return std::max (channelState.pressure, notePressure); }
        float timbre() const noexcept { return noteTimbre >= 0.0f ? noteTimbre : channelState.timbre; }

    private:
        ChannelExpressionState channelState {};
        float notePitchBend = 0.0f;
        float notePressure = 0.0f;
        float noteTimbre = -1.0f;
    };
}
