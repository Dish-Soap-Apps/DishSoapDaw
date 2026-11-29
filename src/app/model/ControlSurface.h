#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cmath>

namespace dishsoap::control_surface
{
    enum class Protocol { off = 0, mackieControl, hui };

    inline Protocol protocolFromInt (int value) noexcept
    {
        return static_cast<Protocol> (juce::jlimit (0, 2, value));
    }

    inline juce::String protocolName (Protocol protocol)
    {
        switch (protocol)
        {
            case Protocol::mackieControl: return "Mackie Control (MCU)";
            case Protocol::hui:           return "HUI";
            case Protocol::off:           break;
        }
        return "Off";
    }

    enum class Command
    {
        none = 0,
        play,
        stop,
        playStop,
        record,
        loop,
        punch,
        rewind,
        fastForward,
        previousMarker,
        nextMarker,
        addMarker,
        tapTempo,
        captureMidi,
        backToArrangement,
        panic,
        undo,
        redo
    };

    inline juce::String commandId (Command command)
    {
        switch (command)
        {
            case Command::play:              return "play";
            case Command::stop:              return "stop";
            case Command::playStop:          return "playStop";
            case Command::record:            return "record";
            case Command::loop:              return "loop";
            case Command::punch:             return "punch";
            case Command::rewind:            return "rewind";
            case Command::fastForward:       return "fastForward";
            case Command::previousMarker:    return "previousMarker";
            case Command::nextMarker:        return "nextMarker";
            case Command::addMarker:         return "addMarker";
            case Command::tapTempo:          return "tapTempo";
            case Command::captureMidi:       return "captureMidi";
            case Command::backToArrangement: return "backToArrangement";
            case Command::panic:             return "panic";
            case Command::undo:              return "undo";
            case Command::redo:              return "redo";
            case Command::none:              break;
        }
        return {};
    }

    inline Command commandFromId (const juce::String& id)
    {
        for (int value = (int) Command::play; value <= (int) Command::redo; ++value)
        {
            const auto command = static_cast<Command> (value);
            if (commandId (command) == id)
                return command;
        }
        return Command::none;
    }

    inline juce::String commandName (Command command)
    {
        switch (command)
        {
            case Command::play:              return "Play";
            case Command::stop:              return "Stop";
            case Command::playStop:          return "Play / Stop";
            case Command::record:            return "Record";
            case Command::loop:              return "Loop";
            case Command::punch:             return "Punch record";
            case Command::rewind:            return "Rewind";
            case Command::fastForward:       return "Fast forward";
            case Command::previousMarker:    return "Previous marker";
            case Command::nextMarker:        return "Next marker";
            case Command::addMarker:         return "Add marker";
            case Command::tapTempo:          return "Tap tempo";
            case Command::captureMidi:       return "Capture MIDI";
            case Command::backToArrangement: return "Back to Arrangement";
            case Command::panic:             return "MIDI panic";
            case Command::undo:              return "Undo";
            case Command::redo:              return "Redo";
            case Command::none:              break;
        }
        return "Unknown command";
    }

    enum class EventType
    {
        none = 0,
        command,
        trackFader,
        trackPanDelta,
        trackArm,
        trackSolo,
        trackMute,
        trackSelect,
        bankDelta
    };

    struct Event
    {
        EventType type = EventType::none;
        Command command = Command::none;
        int strip = -1;       // 0..7 within the current bank; -1 = master
        int delta = 0;        // relative pan or bank movement
        float value = 0.0f;   // absolute fader position
        bool pressed = false;
    };

    // Stateful only for HUI's zone/port switch pairs and split fader bytes.
    // One decoder is owned by the MIDI callback thread; no allocation or locks.
    class Decoder
    {
    public:
        bool decode (Protocol protocol, const juce::MidiMessage& message, Event& event) noexcept
        {
            event = {};
            if (protocol == Protocol::mackieControl)
                return decodeMcu (message, event);
            if (protocol == Protocol::hui)
                return decodeHui (message, event);
            return false;
        }

        void reset() noexcept
        {
            huiZone = -1;
            huiFaderMsb.fill (0);
            huiFaderLsb.fill (0);
        }

    private:
        static bool decodeTransportNote (int note, bool pressed, Event& event) noexcept
        {
            event.type = EventType::command;
            event.pressed = pressed;
            switch (note)
            {
                case 84: event.command = Command::addMarker;    return true;
                case 86: event.command = Command::loop;         return true;
                case 91: event.command = Command::rewind;       return true;
                case 92: event.command = Command::fastForward;  return true;
                case 93: event.command = Command::stop;         return true;
                case 94: event.command = Command::play;         return true;
                case 95: event.command = Command::record;       return true;
                default: event = {};                            return false;
            }
        }

        static bool decodeMcu (const juce::MidiMessage& message, Event& event) noexcept
        {
            if (message.isPitchWheel() && message.getChannel() >= 1 && message.getChannel() <= 9)
            {
                event.type = EventType::trackFader;
                event.strip = message.getChannel() == 9 ? -1 : message.getChannel() - 1;
                event.value = (float) message.getPitchWheelValue() / 16383.0f;
                return true;
            }

            if (message.isController() && message.getControllerNumber() >= 16
                && message.getControllerNumber() <= 23)
            {
                const int raw = message.getControllerValue();
                event.type = EventType::trackPanDelta;
                event.strip = message.getControllerNumber() - 16;
                event.delta = raw == 64 ? 0 : (raw < 64 ? raw : -(raw - 64));
                return true;
            }

            if (! message.isNoteOnOrOff())
                return false;
            const int note = message.getNoteNumber();
            const bool pressed = message.isNoteOn() && message.getVelocity() > 0.0f;
            event.pressed = pressed;
            if (note >= 0 && note < 8)       { event.type = EventType::trackArm;    event.strip = note;      return true; }
            if (note >= 8 && note < 16)      { event.type = EventType::trackSolo;   event.strip = note - 8;  return true; }
            if (note >= 16 && note < 24)     { event.type = EventType::trackMute;   event.strip = note - 16; return true; }
            if (note >= 24 && note < 32)     { event.type = EventType::trackSelect; event.strip = note - 24; return true; }
            if (note >= 46 && note <= 49)
            {
                event.type = EventType::bankDelta;
                event.delta = note == 46 ? -8 : note == 47 ? 8 : note == 48 ? -1 : 1;
                return true;
            }
            return decodeTransportNote (note, pressed, event);
        }

        bool decodeHui (const juce::MidiMessage& message, Event& event) noexcept
        {
            if (message.isPitchWheel() && message.getChannel() >= 1 && message.getChannel() <= 8)
            {
                event.type = EventType::trackFader;
                event.strip = message.getChannel() - 1;
                event.value = (float) message.getPitchWheelValue() / 16383.0f;
                return true;
            }

            if (! message.isController())
                return false;
            const int cc = message.getControllerNumber();
            const int value = message.getControllerValue();
            if (cc == 15)
            {
                huiZone = value & 0x7f;
                return true;
            }
            if (cc >= 0 && cc < 8)
            {
                huiFaderMsb[(size_t) cc] = value;
                event.type = EventType::trackFader;
                event.strip = cc;
                event.value = (float) ((value << 7) | huiFaderLsb[(size_t) cc]) / 16383.0f;
                return true;
            }
            if (cc >= 32 && cc < 40)
            {
                const int strip = cc - 32;
                huiFaderLsb[(size_t) strip] = value;
                event.type = EventType::trackFader;
                event.strip = strip;
                event.value = (float) ((huiFaderMsb[(size_t) strip] << 7) | value) / 16383.0f;
                return true;
            }
            if (cc >= 64 && cc < 72)
            {
                event.type = EventType::trackPanDelta;
                event.strip = cc - 64;
                event.delta = value > 0x40 ? value - 0x40 : -value;
                return true;
            }
            if (cc != 47 || huiZone < 0)
                return false;

            const int port = value & 7;
            event.pressed = (value & 0x40) != 0;
            if (huiZone >= 0 && huiZone < 8)
            {
                event.strip = huiZone;
                event.type = port == 1 ? EventType::trackSelect
                           : port == 2 ? EventType::trackMute
                           : port == 3 ? EventType::trackSolo
                           : port == 7 ? EventType::trackArm : EventType::none;
                return event.type != EventType::none;
            }
            if (huiZone == 0x0a)
            {
                event.type = EventType::bankDelta;
                event.delta = port == 0 ? -1 : port == 1 ? -8 : port == 2 ? 1
                                                                    : port == 3 ? 8 : 0;
                return event.delta != 0;
            }
            if (huiZone == 0x0e)
            {
                event.type = EventType::command;
                switch (port)
                {
                    case 1: event.command = Command::rewind;      return true;
                    case 2: event.command = Command::fastForward; return true;
                    case 3: event.command = Command::stop;        return true;
                    case 4: event.command = Command::play;        return true;
                    case 5: event.command = Command::record;      return true;
                    default: event = {};                          return false;
                }
            }
            if (huiZone == 0x0f && port == 4)
            {
                event.type = EventType::command;
                event.command = Command::loop;
                return true;
            }
            if (huiZone == 0x1d && (port == 0 || port == 1))
            {
                event.type = EventType::command;
                event.command = port == 0 ? Command::playStop : Command::record;
                return true;
            }
            return false;
        }

        int huiZone = -1;
        std::array<int, 8> huiFaderMsb {};
        std::array<int, 8> huiFaderLsb {};
    };

    inline float gainDbFromFader (float position01) noexcept
    {
        // The top 20% covers the precision region around unity; the long lower
        // throw reaches silence without wasting most of the physical travel.
        const float p = juce::jlimit (0.0f, 1.0f, position01);
        if (p <= 0.8f)
            return -60.0f + p * (60.0f / 0.8f);
        return (p - 0.8f) * (6.0f / 0.2f);
    }

    inline float faderFromGainDb (float gainDb) noexcept
    {
        const float dB = juce::jlimit (-60.0f, 6.0f, gainDb);
        return dB <= 0.0f ? (dB + 60.0f) * (0.8f / 60.0f)
                          : 0.8f + dB * (0.2f / 6.0f);
    }
}
