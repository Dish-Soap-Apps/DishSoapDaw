#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
#include "../engine/PlaybackEngine.h"

namespace dishsoap
{
    // Lock-free multi-port external hardware MIDI output router.
    //
    // Threading contract:
    //  - Audio thread (single producer): calls pushMessage() only. Zero locks,
    //    zero allocations, zero system calls.
    //  - Message thread: calls configurePorts() when track routing changes.
    //    Unchanged ports stay open seamlessly; closed ports receive All Notes
    //    Off + All Sound Off before closing so external hardware never hangs.
    //  - High-priority worker thread (started lazily when at least one hardware
    //    port is open): drains the SPSC ring and schedules timestamped blocks
    //    onto each juce::MidiOutput's OS send queue.
    class ExternalMidiOutput final : public ExternalMidiSink,
                                     private juce::Thread
    {
    public:
        static constexpr int maxPorts = 16;
        static constexpr int queueCapacity = 2048;

        using TestSink = std::function<void (int portSlot, const juce::MidiMessage&)>;

        ExternalMidiOutput() : juce::Thread ("External MIDI output") {}

        ~ExternalMidiOutput() override
        {
            signalThreadShouldExit();
            notify();
            stopThread (2000);
            const juce::ScopedLock lock (portLock);
            for (auto& slot : ports)
                closeSlot (slot);
        }

        // Message thread: map port slots 0..N-1 to the requested unique device
        // identifiers. Reuses already-open outputs whose identifier is still
        // needed so rebuilding engine state during playback never drops notes.
        // Returns the number of slots configured (<= maxPorts).
        int configurePorts (const std::vector<juce::String>& identifiers)
        {
            const int wantedCount = juce::jmin (maxPorts, (int) identifiers.size());
            std::array<PortSlot, maxPorts> nextSlots;

            // Gather existing open devices so we can move any still-used port
            // without closing/reopening it.
            std::array<PortSlot, maxPorts> previousSlots;
            {
                const juce::ScopedLock lock (portLock);
                for (int i = 0; i < maxPorts; ++i)
                    previousSlots[(size_t) i] = std::move (ports[(size_t) i]);
            }

            bool anyOpen = false;
            for (int i = 0; i < wantedCount; ++i)
            {
                const auto& wantedId = identifiers[(size_t) i];
                if (wantedId.isEmpty())
                    continue;

                // Reuse matching existing open device if present.
                for (auto& prev : previousSlots)
                {
                    if (prev.output != nullptr && prev.identifier == wantedId)
                    {
                        nextSlots[(size_t) i] = std::move (prev);
                        anyOpen = true;
                        break;
                    }
                }

                if (nextSlots[(size_t) i].output == nullptr)
                {
                    if (auto opened = juce::MidiOutput::openDevice (wantedId))
                    {
                        opened->startBackgroundThread();
                        nextSlots[(size_t) i].identifier = wantedId;
                        nextSlots[(size_t) i].output = std::move (opened);
                        anyOpen = true;
                    }
                }
            }

            // Close any previously open ports that are no longer needed.
            for (auto& prev : previousSlots)
                closeSlot (prev);

            {
                const juce::ScopedLock lock (portLock);
                for (int i = 0; i < maxPorts; ++i)
                    ports[(size_t) i] = std::move (nextSlots[(size_t) i]);
            }

            hasOpenPortsA.store (anyOpen, std::memory_order_release);
            if (anyOpen && ! isThreadRunning())
                startThread (juce::Thread::Priority::high);
            if (anyOpen)
                notify();

            return wantedCount;
        }

        // True if the slot currently holds an open hardware MIDI output.
        bool isPortOpen (int portSlot) const
        {
            if (portSlot < 0 || portSlot >= maxPorts)
                return false;
            const juce::ScopedLock lock (portLock);
            return ports[(size_t) portSlot].output != nullptr;
        }

        // Audio thread (single producer): enqueue one short MIDI message (1..3
        // bytes) onto `portSlot`. When `forceChannel` is 1..16, channel-voice
        // messages are remapped to that channel without allocating.
        bool pushMessage (int portSlot, int forceChannel,
                          const juce::MidiMessage& message,
                          double targetTimeMs) noexcept override
        {
            const int size = message.getRawDataSize();
            if (portSlot < 0 || portSlot >= maxPorts || size < 1 || size > 3)
                return false;

            int s1, n1, s2, n2;
            fifo.prepareToWrite (1, s1, n1, s2, n2);
            if (n1 <= 0)
            {
                overflowed.store (true, std::memory_order_relaxed);
                return false;
            }

            auto& ev = ring[(size_t) s1];
            ev.portSlot = portSlot;
            ev.size = (juce::uint8) size;
            ev.targetTimeMs = targetTimeMs;
            ev.data = { 0, 0, 0 };
            const auto* raw = message.getRawData();
            for (int i = 0; i < size; ++i)
                ev.data[(size_t) i] = raw[i];

            if (forceChannel >= 1 && forceChannel <= 16)
            {
                const juce::uint8 status = ev.data[0] & 0xF0u;
                if (status >= 0x80u && status <= 0xE0u)
                    ev.data[0] = (juce::uint8) (status | (juce::uint8) (forceChannel - 1));
            }

            fifo.finishedWrite (1);
            return true;
        }

        // Latched overflow indicator; reading clears it.
        bool hadOverflow() noexcept
        {
            return overflowed.exchange (false, std::memory_order_relaxed);
        }

        // Test seam: capture drained events without opening OS MIDI hardware.
        void setTestSink (TestSink sink)
        {
            const juce::ScopedLock lock (portLock);
            testSink = std::move (sink);
        }

        // Deterministically drain all queued events on the calling thread
        // (intended for unit tests).
        int flushForTests()
        {
            return drainQueue (true);
        }

    private:
        struct Event
        {
            int portSlot = -1;
            std::array<juce::uint8, 3> data {};
            juce::uint8 size = 0;
            double targetTimeMs = 0.0;
        };

        struct PortSlot
        {
            juce::String identifier;
            std::unique_ptr<juce::MidiOutput> output;
        };

        static void closeSlot (PortSlot& slot)
        {
            if (slot.output != nullptr)
            {
                slot.output->clearAllPendingMessages();
                for (int ch = 1; ch <= 16; ++ch)
                {
                    slot.output->sendMessageNow (juce::MidiMessage::controllerEvent (ch, 64, 0));
                    slot.output->sendMessageNow (juce::MidiMessage::allNotesOff (ch));
                    slot.output->sendMessageNow (juce::MidiMessage::allSoundOff (ch));
                }
                slot.output->stopBackgroundThread();
                slot.output.reset();
            }
            slot.identifier.clear();
        }

        int drainQueue (bool immediateToSinkOnly)
        {
            const int ready = fifo.getNumReady();
            if (ready <= 0)
                return 0;

            int s1, n1, s2, n2;
            fifo.prepareToRead (ready, s1, n1, s2, n2);
            const double nowMs = juce::Time::getMillisecondCounterHiRes();

            const juce::ScopedLock lock (portLock);
            auto dispatch = [&] (const Event& ev)
            {
                if (ev.portSlot < 0 || ev.portSlot >= maxPorts || ev.size < 1 || ev.size > 3)
                    return;
                const juce::MidiMessage msg (ev.data.data(), (int) ev.size, 0.0);
                if (testSink != nullptr)
                    testSink (ev.portSlot, msg);
                if (immediateToSinkOnly)
                    return;

                auto* out = ports[(size_t) ev.portSlot].output.get();
                if (out == nullptr)
                    return;

                if (ev.targetTimeMs > nowMs + 0.5 && ev.targetTimeMs < nowMs + 250.0)
                {
                    juce::MidiBuffer block;
                    block.addEvent (msg, 0);
                    out->sendBlockOfMessages (block, ev.targetTimeMs, 1000000.0);
                }
                else
                {
                    out->sendMessageNow (msg);
                }
            };

            for (int i = 0; i < n1; ++i)
                dispatch (ring[(size_t) (s1 + i)]);
            for (int i = 0; i < n2; ++i)
                dispatch (ring[(size_t) (s2 + i)]);

            fifo.finishedRead (n1 + n2);
            return n1 + n2;
        }

        void run() override
        {
            while (! threadShouldExit())
            {
                const int drained = drainQueue (false);
                if (drained == 0)
                    wait (hasOpenPortsA.load (std::memory_order_acquire) ? 1 : 25);
            }
        }

        juce::CriticalSection portLock;
        std::array<PortSlot, maxPorts> ports {};
        TestSink testSink;

        juce::AbstractFifo fifo { queueCapacity };
        std::array<Event, queueCapacity> ring {};
        std::atomic<bool> hasOpenPortsA { false };
        std::atomic<bool> overflowed { false };

        JUCE_DECLARE_NON_COPYABLE (ExternalMidiOutput)
    };
}
