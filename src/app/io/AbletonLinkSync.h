#pragma once

#include <ableton/Link.hpp>
#include <ableton/link/HostTimeFilter.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace dishsoap
{
    // Thin ownership boundary around the Link SDK. Session state is captured
    // and changed only by the audio callback; the message thread communicates
    // requests and receives observations through atomics. This follows Link's
    // separate audio/app session-state contract and keeps the callback free of
    // locks, allocation and UI/model access.
    class AbletonLinkSync
    {
    public:
        enum class Mode : int
        {
            off = 0,
            tempoAndPhase = 1,
            tempoPhaseAndTransport = 2
        };

        struct Snapshot
        {
            bool enabled = false;
            bool playing = false;
            double tempo = 120.0;
            double beat = 0.0;
            double phase = 0.0;
            double quantum = 4.0;
            std::size_t peers = 0;
            std::uint64_t transportGeneration = 0;
        };

        explicit AbletonLinkSync (double initialTempo = 120.0)
            : link (clampTempo (initialTempo))
        {
        }

        ~AbletonLinkSync()
        {
            // Link owns networking threads. Disable discovery before its
            // destructor begins tearing those resources down.
            mode.store ((int) Mode::off, std::memory_order_release);
            link.enableStartStopSync (false);
            link.enable (false);
        }

        AbletonLinkSync (const AbletonLinkSync&) = delete;
        AbletonLinkSync& operator= (const AbletonLinkSync&) = delete;

        void setMode (Mode newMode, double projectTempo)
        {
            const auto oldMode = getMode();
            if (oldMode == newMode)
                return;

            if (newMode == Mode::off)
            {
                mode.store ((int) Mode::off, std::memory_order_release);
                link.enableStartStopSync (false);
                link.enable (false);
                peers.store (0, std::memory_order_relaxed);
                return;
            }

            // Establish this participant's solo-session tempo before network
            // discovery starts. Once connected, tempo changes go through the
            // audio-thread request path so joining never races a session-state
            // capture or writes from two Link contexts concurrently.
            if (oldMode == Mode::off)
            {
                auto state = link.captureAppSessionState();
                state.setTempo (clampTempo (projectTempo), link.clock().micros());
                link.commitAppSessionState (state);
                observedPlaying.store (state.isPlaying(), std::memory_order_relaxed);
                snapshotPlaying.store (state.isPlaying(), std::memory_order_relaxed);
                snapshotTempo.store (state.tempo(), std::memory_order_relaxed);
                link.enable (true);
            }

            link.enableStartStopSync (newMode == Mode::tempoPhaseAndTransport);
            mode.store ((int) newMode, std::memory_order_release);
        }

        Mode getMode() const noexcept
        {
            return static_cast<Mode> (mode.load (std::memory_order_acquire));
        }

        bool isEnabled() const noexcept { return getMode() != Mode::off; }
        bool followsTransport() const noexcept
        {
            return getMode() == Mode::tempoPhaseAndTransport;
        }

        // Called when the device is prepared/stopped, before its callback runs.
        void prepare (double newSampleRate, int newOutputLatencySamples) noexcept
        {
            sampleRate.store (newSampleRate > 0.0 ? newSampleRate : 44100.0,
                              std::memory_order_relaxed);
            outputLatencySamples.store (newOutputLatencySamples,
                                        std::memory_order_relaxed);
            sampleTime = 0.0;
            hostTimeFilter.reset();
        }

        void setOutputLatencySamples (int samples) noexcept
        {
            outputLatencySamples.store (samples, std::memory_order_relaxed);
        }

        // User-originated changes are queued for the next audio buffer, where
        // Link can timestamp them at the speaker-facing edge of that buffer.
        void requestTempo (double bpm) noexcept
        {
            requestedTempo.store (clampTempo (bpm), std::memory_order_relaxed);
            tempoRequest.fetch_add (1, std::memory_order_release);
        }

        void requestTransport (bool shouldPlay, double projectBeat,
                               double launchQuantum) noexcept
        {
            requestedPlaying.store (shouldPlay, std::memory_order_relaxed);
            requestedBeat.store (projectBeat, std::memory_order_relaxed);
            requestedQuantum.store (validQuantum (launchQuantum),
                                    std::memory_order_relaxed);
            transportRequest.fetch_add (1, std::memory_order_release);
        }

        // Keep the regression between device sample time and host time warm
        // while the live callback is intentionally silent during offline
        // export. No Link session state is read or changed here.
        void advanceAudioClock (int numSamples) noexcept
        {
            if (numSamples <= 0)
                return;
            if (getMode() != Mode::off)
                (void) hostTimeFilter.sampleTimeToHostTime (sampleTime);
            sampleTime += (double) numSamples;
        }

        // Audio thread only. projectBeat is the arrangement position at the
        // beginning of this callback and quantum is the current bar length in
        // quarter notes.
        void processAudioBlock (int numSamples, double projectBeat,
                                double launchQuantum) noexcept
        {
            if (numSamples <= 0 || getMode() == Mode::off)
            {
                sampleTime += numSamples > 0 ? (double) numSamples : 0.0;
                return;
            }

            const double sr = sampleRate.load (std::memory_order_relaxed);
            auto outputTime = hostTimeFilter.sampleTimeToHostTime (sampleTime);
            sampleTime += (double) numSamples;
            outputTime += std::chrono::microseconds ((std::int64_t) std::llround (
                1.0e6 * outputLatencySamples.load (std::memory_order_relaxed) / sr));

            const double quantum = validQuantum (launchQuantum);
            auto state = link.captureAudioSessionState();
            bool changed = false;

            const auto tempoSequence = tempoRequest.load (std::memory_order_acquire);
            if (tempoSequence != handledTempoRequest)
            {
                state.setTempo (requestedTempo.load (std::memory_order_relaxed), outputTime);
                handledTempoRequest = tempoSequence;
                changed = true;
            }

            const auto transportSequence = transportRequest.load (std::memory_order_acquire);
            const bool localTransportRequest = transportSequence != handledTransportRequest;
            if (localTransportRequest)
            {
                const bool play = requestedPlaying.load (std::memory_order_relaxed);
                state.setIsPlayingAndRequestBeatAtTime (
                    play, outputTime, requestedBeat.load (std::memory_order_relaxed),
                    requestedQuantum.load (std::memory_order_relaxed));
                handledTransportRequest = transportSequence;
                changed = true;
            }

            const bool sessionPlaying = state.isPlaying();
            const bool previousPlaying = observedPlaying.load (std::memory_order_relaxed);
            if (! localTransportRequest && followsTransport()
                && sessionPlaying && ! previousPlaying)
            {
                // Every Link client owns its beat magnitude. Map this DAW's
                // current arrangement beat to the shared start time without
                // forcing/disrupting the other peers' timeline.
                state.requestBeatAtStartPlayingTime (projectBeat, quantum);
                changed = true;
            }

            if (changed)
                link.commitAudioSessionState (state);

            if (sessionPlaying != previousPlaying)
            {
                observedPlaying.store (sessionPlaying, std::memory_order_relaxed);
                transportGeneration.fetch_add (1, std::memory_order_release);
            }

            snapshotSequence.fetch_add (1, std::memory_order_acq_rel); // writer active (odd)
            snapshotTempo.store (state.tempo(), std::memory_order_relaxed);
            snapshotBeat.store (state.beatAtTime (outputTime, quantum),
                                std::memory_order_relaxed);
            snapshotPhase.store (state.phaseAtTime (outputTime, quantum),
                                 std::memory_order_relaxed);
            snapshotTimeMicros.store (outputTime.count(), std::memory_order_relaxed);
            snapshotQuantum.store (quantum, std::memory_order_relaxed);
            snapshotPlaying.store (sessionPlaying, std::memory_order_relaxed);
            peers.store (link.numPeers(), std::memory_order_relaxed);
            snapshotSequence.fetch_add (1, std::memory_order_release); // stable (even)
        }

        Snapshot snapshot() const noexcept
        {
            Snapshot result;
            result.enabled = isEnabled();
            std::uint64_t before = 0, after = 0;
            std::int64_t capturedMicros = 0;
            do
            {
                before = snapshotSequence.load (std::memory_order_acquire);
                if ((before & 1u) != 0u)
                    continue;
                result.playing = snapshotPlaying.load (std::memory_order_relaxed);
                result.tempo = snapshotTempo.load (std::memory_order_relaxed);
                result.beat = snapshotBeat.load (std::memory_order_relaxed);
                result.phase = snapshotPhase.load (std::memory_order_relaxed);
                result.quantum = snapshotQuantum.load (std::memory_order_relaxed);
                result.peers = peers.load (std::memory_order_relaxed);
                capturedMicros = snapshotTimeMicros.load (std::memory_order_relaxed);
                after = snapshotSequence.load (std::memory_order_acquire);
            }
            while (before != after || (after & 1u) != 0u);

            if (capturedMicros != 0)
            {
                const double sr = sampleRate.load (std::memory_order_relaxed);
                const auto latencyMicros = (std::int64_t) std::llround (
                    1.0e6 * outputLatencySamples.load (std::memory_order_relaxed) / sr);
                const auto nowAtOutput = link.clock().micros().count() + latencyMicros;
                const double elapsedMinutes = static_cast<double> (
                    nowAtOutput - capturedMicros) / 60.0e6;
                result.beat += elapsedMinutes * result.tempo;
                result.phase = std::fmod (result.beat, result.quantum);
                if (result.phase < 0.0)
                    result.phase += result.quantum;
            }
            result.transportGeneration = transportGeneration.load (std::memory_order_acquire);
            return result;
        }

        // Link beat magnitudes are client-local. Choose the equivalent beat in
        // the shared phase nearest the DAW's current arrangement position.
        static double nearestPhaseAlignedBeat (double linkBeat, double projectBeat,
                                               double quantum) noexcept
        {
            quantum = validQuantum (quantum);
            return linkBeat + std::round ((projectBeat - linkBeat) / quantum) * quantum;
        }

    private:
        static double clampTempo (double bpm) noexcept
        {
            return bpm < 20.0 ? 20.0 : bpm > 999.0 ? 999.0 : bpm;
        }

        static double validQuantum (double quantum) noexcept
        {
            return std::isfinite (quantum) && quantum > 0.0 ? quantum : 4.0;
        }

        ableton::Link link;
        ableton::link::HostTimeFilter<ableton::Link::Clock> hostTimeFilter;
        std::atomic<int> mode { (int) Mode::off };
        std::atomic<double> sampleRate { 44100.0 };
        std::atomic<int> outputLatencySamples { 0 };
        double sampleTime = 0.0; // audio thread only

        std::atomic<double> requestedTempo { 120.0 };
        std::atomic<std::uint64_t> tempoRequest { 0 };
        std::uint64_t handledTempoRequest = 0; // audio thread only
        std::atomic<bool> requestedPlaying { false };
        std::atomic<double> requestedBeat { 0.0 };
        std::atomic<double> requestedQuantum { 4.0 };
        std::atomic<std::uint64_t> transportRequest { 0 };
        std::uint64_t handledTransportRequest = 0; // audio thread only

        std::atomic<bool> observedPlaying { false };
        std::atomic<bool> snapshotPlaying { false };
        std::atomic<double> snapshotTempo { 120.0 };
        std::atomic<double> snapshotBeat { 0.0 };
        std::atomic<double> snapshotPhase { 0.0 };
        std::atomic<std::int64_t> snapshotTimeMicros { 0 };
        std::atomic<double> snapshotQuantum { 4.0 };
        std::atomic<std::size_t> peers { 0 };
        std::atomic<std::uint64_t> snapshotSequence { 0 };
        std::atomic<std::uint64_t> transportGeneration { 0 };
    };
}
