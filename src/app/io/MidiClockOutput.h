#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>
#include "../model/MidiSync.h"
#include "../model/TransportTime.h"

namespace dishsoap
{
    // A drift-free MIDI sync master. A small high-priority coordinator thread
    // fills JUCE's timestamped MIDI output queue ahead of the wall clock; the
    // operating system's MIDI thread performs the actual sends. No timing work
    // is done by the 30 Hz UI timer.
    class MidiClockOutput final : private juce::Thread
    {
    public:
        MidiClockOutput() : juce::Thread ("MIDI sync scheduler")
        {
            startThread (juce::Thread::Priority::high);
        }

        ~MidiClockOutput() override
        {
            signalThreadShouldExit();
            notify();
            stopThread (2000);
            const juce::ScopedLock lock (outputLock);
            closeOutput();
        }

        bool setDeviceIdentifier (const juce::String& identifier)
        {
            std::unique_ptr<juce::MidiOutput> opened;
            if (identifier.isNotEmpty())
            {
                opened = juce::MidiOutput::openDevice (identifier);
                if (opened == nullptr) return false;
                opened->startBackgroundThread();
            }

            {
                const juce::ScopedLock lock (outputLock);
                closeOutput();
                output = std::move (opened);
                activeIdentifier = identifier;
                ++configurationGeneration;
            }
            notify();
            return true;
        }

        juce::String getDeviceIdentifier() const
        {
            const juce::ScopedLock lock (outputLock);
            return activeIdentifier;
        }

        bool hasOpenDevice() const
        {
            const juce::ScopedLock lock (outputLock);
            return output != nullptr;
        }

        void setEnabled (bool shouldSend) noexcept
        {
            enabled.store (shouldSend, std::memory_order_relaxed);
            notify();
        }

        bool isEnabled() const noexcept
        {
            return enabled.load (std::memory_order_relaxed);
        }

        void setMachineControlFrameRate (int rate) noexcept
        {
            machineControlRate.store (juce::jlimit (0, 3, rate),
                                      std::memory_order_relaxed);
        }

        void requestLocate (double seconds, double quarter) noexcept
        {
            positionObservationMs.store (juce::Time::getMillisecondCounterHiRes(),
                                         std::memory_order_relaxed);
            positionSeconds.store (seconds, std::memory_order_relaxed);
            positionQuarter.store (quarter, std::memory_order_relaxed);
            ++locateGeneration;
            notify();
        }

        // May be called freely from the message thread. All values are
        // atomics so the scheduling thread never waits on the project model.
        void updateTransport (bool isPlaying, bool isRecording,
                              double seconds, double quarter, double bpm) noexcept
        {
            positionObservationMs.store (juce::Time::getMillisecondCounterHiRes(),
                                         std::memory_order_relaxed);
            positionSeconds.store (seconds, std::memory_order_relaxed);
            positionQuarter.store (quarter, std::memory_order_relaxed);
            tempoBpm.store (bpm, std::memory_order_relaxed);
            recording.store (isRecording, std::memory_order_relaxed);
            playing.store (isPlaying, std::memory_order_release);
            notify();
        }

    private:
        void closeOutput()
        {
            if (output != nullptr)
            {
                output->clearAllPendingMessages();
                // A device switch/disable must not leave the old slave rolling.
                output->sendMessageNow (juce::MidiMessage::midiStop());
                output->sendMessageNow (juce::MidiMessage::midiMachineControlCommand (
                    juce::MidiMessage::mmc_stop));
                output->stopBackgroundThread();
                output.reset();
            }
            activeIdentifier.clear();
        }

        static transport_time::FrameRate frameRateFromIndex (int index) noexcept
        {
            return static_cast<transport_time::FrameRate> (juce::jlimit (0, 3, index));
        }

        static juce::MidiMessage::SmpteTimecodeType midiFrameRateFromIndex (int index) noexcept
        {
            return static_cast<juce::MidiMessage::SmpteTimecodeType> (juce::jlimit (0, 3, index));
        }

        static void sendLocate (juce::MidiOutput& destination,
                                double seconds, double quarter, int rateIndex,
                                double nowMs, double& nextClockMs)
        {
            const auto command = midi_sync::locateCommand (quarter);
            const auto tc = transport_time::timecodeFromSeconds (
                seconds, frameRateFromIndex (rateIndex));
            destination.clearAllPendingMessages();
            destination.sendMessageNow (juce::MidiMessage::fullFrame (
                tc.hours % 24, tc.minutes, tc.seconds, tc.frames,
                midiFrameRateFromIndex (rateIndex)));
            destination.sendMessageNow (juce::MidiMessage::midiMachineControlGoto (
                tc.hours % 24, tc.minutes, tc.seconds, tc.frames));
            destination.sendMessageNow (juce::MidiMessage::songPositionPointer (
                command.songPosition));
            destination.sendMessageNow (command.useContinue
                ? juce::MidiMessage::midiContinue()
                : juce::MidiMessage::midiStart());
            destination.sendMessageNow (juce::MidiMessage::midiMachineControlCommand (
                juce::MidiMessage::mmc_play));
            nextClockMs = nowMs + 2.0;
        }

        static void scheduleClockWindow (juce::MidiOutput& destination,
                                         double nowMs, double bpm,
                                         double& nextClockMs)
        {
            constexpr double lookAheadMs = 45.0;
            constexpr double timestampRate = 1000000.0; // buffer units are microseconds
            const double startMs = nowMs + 1.0;          // JUCE requires a future start
            const double horizonMs = nowMs + lookAheadMs;
            if (nextClockMs < startMs - 100.0)
                nextClockMs = startMs;

            juce::MidiBuffer messages;
            while (nextClockMs < horizonMs)
            {
                const double deadline = std::max (nextClockMs, startMs);
                const int offset = juce::jmax (0, juce::roundToInt (
                    (deadline - startMs) * 1000.0));
                messages.addEvent (juce::MidiMessage::midiClock(), offset);
                nextClockMs = deadline + midi_sync::clockIntervalMs (bpm);
            }

            if (! messages.isEmpty())
                destination.sendBlockOfMessages (messages, startMs, timestampRate);
        }

        static void scheduleMtcWindow (juce::MidiOutput& destination,
                                       double nowMs, double positionSeconds,
                                       double positionObservationMs, int rateIndex,
                                       double& nextMtcMs, int& sequence,
                                       std::array<int, 8>& cycleNibbles)
        {
            constexpr double lookAheadMs = 45.0;
            constexpr double timestampRate = 1000000.0;
            const double startMs = nowMs + 1.0;
            const double horizonMs = nowMs + lookAheadMs;
            const auto rate = frameRateFromIndex (rateIndex);
            const double intervalMs = 1000.0
                                    / (transport_time::exactFramesPerSecond (rate) * 4.0);
            if (nextMtcMs < startMs - 100.0)
            {
                nextMtcMs = startMs;
                sequence = 0;
            }

            juce::MidiBuffer messages;
            while (nextMtcMs < horizonMs)
            {
                const double deadline = std::max (nextMtcMs, startMs);
                if (sequence == 0)
                {
                    const double projectedSeconds = juce::jmax (
                        0.0, positionSeconds + (deadline - positionObservationMs) * 0.001);
                    const auto tc = transport_time::timecodeFromSeconds (
                        std::fmod (projectedSeconds, 86400.0), rate);
                    cycleNibbles = midi_sync::quarterFrameNibbles ({
                        tc.hours % 24, tc.minutes, tc.seconds, tc.frames, rateIndex });
                }

                const int offset = juce::jmax (0, juce::roundToInt (
                    (deadline - startMs) * 1000.0));
                messages.addEvent (juce::MidiMessage::quarterFrame (
                    sequence, cycleNibbles[(size_t) sequence]), offset);
                sequence = (sequence + 1) & 7;
                nextMtcMs = deadline + intervalMs;
            }

            if (! messages.isEmpty())
                destination.sendBlockOfMessages (messages, startMs, timestampRate);
        }

        void run() override
        {
            bool wasEnabled = false;
            bool wasPlaying = false;
            bool wasRecording = false;
            int seenGeneration = -1;
            int seenLocateGeneration = 0;
            double previousQuarter = 0.0;
            double previousObservationMs = juce::Time::getMillisecondCounterHiRes();
            double nextClockMs = previousObservationMs;
            double nextMtcMs = previousObservationMs;
            int mtcSequence = 0;
            int previousRateIndex = -1;
            std::array<int, 8> mtcNibbles {};

            while (! threadShouldExit())
            {
                const double nowMs = juce::Time::getMillisecondCounterHiRes();
                const bool wantsEnabled = enabled.load (std::memory_order_relaxed);
                const bool wantsPlaying = playing.load (std::memory_order_acquire);
                const bool wantsRecording = recording.load (std::memory_order_relaxed);
                const double seconds = positionSeconds.load (std::memory_order_relaxed);
                const double positionWallMs = positionObservationMs.load (std::memory_order_relaxed);
                const double quarter = positionQuarter.load (std::memory_order_relaxed);
                const double bpm = tempoBpm.load (std::memory_order_relaxed);
                const int rateIndex = machineControlRate.load (std::memory_order_relaxed);
                const int locateRequest = locateGeneration.load (std::memory_order_acquire);

                {
                    const juce::ScopedLock lock (outputLock);
                    const int generation = configurationGeneration.load (std::memory_order_relaxed);
                    const bool canSend = wantsEnabled && output != nullptr;
                    const bool changedOutput = generation != seenGeneration;
                    const bool explicitLocate = locateRequest != seenLocateGeneration;

                    if (changedOutput)
                    {
                        wasEnabled = false;
                        wasPlaying = false;
                        wasRecording = false;
                        seenGeneration = generation;
                        seenLocateGeneration = locateRequest;
                        nextMtcMs = nowMs + 2.0;
                        mtcSequence = 0;
                    }

                    if (rateIndex != previousRateIndex)
                    {
                        nextMtcMs = nowMs + 2.0;
                        mtcSequence = 0;
                        previousRateIndex = rateIndex;
                    }

                    if (canSend)
                    {
                        if (wantsPlaying && (! wasEnabled || ! wasPlaying))
                        {
                            sendLocate (*output, seconds, quarter, rateIndex,
                                        nowMs, nextClockMs);
                            nextMtcMs = nowMs + 2.0;
                            mtcSequence = 0;
                        }
                        else if (! wantsPlaying && wasPlaying)
                        {
                            output->clearAllPendingMessages();
                            output->sendMessageNow (juce::MidiMessage::midiStop());
                            output->sendMessageNow (
                                juce::MidiMessage::midiMachineControlCommand (
                                    juce::MidiMessage::mmc_stop));
                        }
                        else if (wantsPlaying && wasPlaying
                                 && (explicitLocate || midi_sync::isDiscontinuity (
                                     previousQuarter, quarter,
                                     nowMs - previousObservationMs, bpm)))
                        {
                            // SPP is conventionally consumed while stopped. Make
                            // the re-location explicit so hardware sequencers do
                            // not ignore a seek or cycle wrap.
                            output->clearAllPendingMessages();
                            output->sendMessageNow (juce::MidiMessage::midiStop());
                            output->sendMessageNow (
                                juce::MidiMessage::midiMachineControlCommand (
                                    juce::MidiMessage::mmc_stop));
                            sendLocate (*output, seconds, quarter, rateIndex,
                                        nowMs, nextClockMs);
                            nextMtcMs = nowMs + 2.0;
                            mtcSequence = 0;
                        }

                        if (wantsRecording != wasRecording)
                            output->sendMessageNow (
                                juce::MidiMessage::midiMachineControlCommand (
                                    wantsRecording ? juce::MidiMessage::mmc_recordStart
                                                   : juce::MidiMessage::mmc_recordStop));

                        if (wantsPlaying)
                        {
                            scheduleClockWindow (*output, nowMs, bpm, nextClockMs);
                            scheduleMtcWindow (*output, nowMs, seconds, positionWallMs,
                                               rateIndex, nextMtcMs, mtcSequence, mtcNibbles);
                        }
                    }
                    else if (wasEnabled && wasPlaying && output != nullptr)
                    {
                        output->clearAllPendingMessages();
                        output->sendMessageNow (juce::MidiMessage::midiStop());
                        output->sendMessageNow (juce::MidiMessage::midiMachineControlCommand (
                            juce::MidiMessage::mmc_stop));
                    }

                    wasEnabled = canSend;
                    wasPlaying = canSend && wantsPlaying;
                    wasRecording = canSend && wantsRecording;
                    seenLocateGeneration = locateRequest;
                }

                previousQuarter = quarter;
                previousObservationMs = nowMs;
                wait (10);
            }

            const juce::ScopedLock lock (outputLock);
            if (output != nullptr && wasEnabled && wasPlaying)
            {
                output->clearAllPendingMessages();
                output->sendMessageNow (juce::MidiMessage::midiStop());
                output->sendMessageNow (juce::MidiMessage::midiMachineControlCommand (
                    juce::MidiMessage::mmc_stop));
            }
        }

        mutable juce::CriticalSection outputLock;
        std::unique_ptr<juce::MidiOutput> output;
        juce::String activeIdentifier;
        std::atomic<int> configurationGeneration { 0 };
        std::atomic<bool> enabled { false };
        std::atomic<bool> playing { false };
        std::atomic<bool> recording { false };
        std::atomic<double> positionSeconds { 0.0 };
        std::atomic<double> positionObservationMs { 0.0 };
        std::atomic<double> positionQuarter { 0.0 };
        std::atomic<double> tempoBpm { 120.0 };
        std::atomic<int> machineControlRate { 3 };
        std::atomic<int> locateGeneration { 0 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiClockOutput)
    };
}
