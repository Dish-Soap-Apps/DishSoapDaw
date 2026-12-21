#include "PlaybackEngine.h"
#include "core/LinuxRealtime.h"
#include "dsp/FadeCurve.h"
#include "dsp/Resampler.h"

#include <algorithm>
#include <limits>

namespace dishsoap
{
    // One shared windowed-sinc kernel for clip resampling. Built at static-init
    // (before audio starts), read-only thereafter, so it's safe on the audio
    // thread with no per-call setup.
    static const dsp::SincInterpolator kSinc;

    static float readSinc (const LoadedSample& sample, int channel,
                           double position) noexcept
    {
        if (! sample.isStreamed())
            return kSinc.read (sample.buffer.getReadPointer (channel),
                               sample.buffer.getNumSamples(), position);

        // Almost every kernel fits in one cache page. Copying its eight taps
        // under one hazard-pointer acquisition avoids doing an atomic page
        // lookup for every tap while retaining the exact same sinc response.
        const auto centre = (juce::int64) std::floor (position);
        const double fraction = position - (double) centre;
        float window[dsp::SincInterpolator::taps] {};
        sample.copySamplesAt (channel,
            centre - dsp::SincInterpolator::taps / 2 + 1,
            dsp::SincInterpolator::taps, window);
        return kSinc.read (window, dsp::SincInterpolator::taps,
                           dsp::SincInterpolator::taps / 2 - 1 + fraction);
    }

    // One source sample, exactly, for clips that need no resampling.
    static float readWhole (const LoadedSample& sample, int channel, int index) noexcept
    {
        if (! sample.isStreamed())
            return sample.buffer.getSample (channel, index);
        float value = 0.0f;
        sample.copySamplesAt (channel, index, 1, &value);
        return value;
    }

    class PlaybackEngine::RenderWorker final : public juce::Thread
    {
    public:
        RenderWorker (PlaybackEngine& e, int i)
            : juce::Thread ("Dish Soap graph worker " + juce::String (i + 1)),
              engine (e), index (i) {}

        void wake() noexcept { notify(); }

        // The kernel's id for this thread once it is running, for a request
        // to RealtimeKit; 0 until then.
        int waitForSystemThreadId (int timeoutMs) const
        {
            const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
            while (systemThreadId.load (std::memory_order_acquire) == 0
                   && juce::Time::getMillisecondCounter() < deadline)
                juce::Thread::sleep (1);
            return systemThreadId.load (std::memory_order_acquire);
        }

        void run() override
        {
            systemThreadId.store (realtime::currentThreadId(), std::memory_order_release);
            while (! threadShouldExit())
            {
                wait (-1);
                if (! threadShouldExit())
                    engine.runRenderWorker (index);
            }
        }

    private:
        PlaybackEngine& engine;
        int index = 0;
        std::atomic<int> systemThreadId { 0 };
    };

    PlaybackEngine::PlaybackEngine() = default;

    PlaybackEngine::~PlaybackEngine()
    {
        stopRenderWorkers();
    }

    void PlaybackEngine::stopRenderWorkers()
    {
        const int workerCount = renderWorkerCount.exchange (0, std::memory_order_acq_rel);
        for (int i = 0; i < workerCount; ++i)
            if (renderWorkers[(size_t) i] != nullptr)
            {
                renderWorkers[(size_t) i]->signalThreadShouldExit();
                renderWorkers[(size_t) i]->wake();
            }
        for (int i = 0; i < workerCount; ++i)
            if (renderWorkers[(size_t) i] != nullptr)
            {
                renderWorkers[(size_t) i]->stopThread (-1);
                renderWorkers[(size_t) i].reset();
                realtime::forget (i + 1);   // slot 0 is the device thread's
            }
    }

    void PlaybackEngine::startRenderWorkers (int maxBlockSize)
    {
        stopRenderWorkers();
        const int desiredWorkers = juce::jlimit (0, maxRenderWorkers,
                                                 juce::SystemStats::getNumCpus() - 1);
        // Priority 8 is SCHED_RR 79 on Linux: the same as the patched ALSA
        // callback thread (cmake/JuceAudioFixes.cmake) and below PipeWire's
        // data loop (88), so heavy plug-in DSP here cannot delay the server.
        const auto realtime = juce::Thread::RealtimeOptions()
            .withPriority (8)
            .withApproximateAudioProcessingTime (maxBlockSize, sampleRate)
            .withPeriodHz (sampleRate / (double) juce::jmax (1, maxBlockSize));
        int startedWorkers = 0;
        workersWatchedForRealtime.store (false, std::memory_order_release);
        for (int i = 0; i < desiredWorkers; ++i)
        {
            auto worker = std::make_unique<RenderWorker> (*this, startedWorkers);
            bool started = worker->startRealtimeThread (realtime);
           #if JUCE_LINUX
            // The kernel refuses a realtime thread on a stock desktop install
            // (the account has no realtime limit). RealtimeKit grants one to
            // ordinary programs: start the worker as an ordinary thread and
            // ask the service to promote it.
            if (! started && worker->startThread (juce::Thread::Priority::high))
            {
                const int threadId = worker->waitForSystemThreadId (500);
                started = realtime::makeThreadRealtime (threadId, startedWorkers + 1);
                if (! started)
                {
                    worker->signalThreadShouldExit();
                    worker->wake();
                    worker->stopThread (1000);
                }
            }
            // A device callback cannot safely wait on an ordinary Linux
            // scheduler thread. Keep rendering on the device thread when
            // realtime scheduling is unavailable both ways, and retry at the
            // next prepare.
            if (! started)
            {
                renderWorkerStartFailed.store (true, std::memory_order_release);
                break;
            }
           #else
            if (! started)
                started = worker->startThread (juce::Thread::Priority::high);
           #endif
            if (started)
            {
               #if JUCE_LINUX
                renderWorkerThreadIds[(size_t) startedWorkers].store (
                    worker->waitForSystemThreadId (500), std::memory_order_release);
               #endif
                renderWorkers[(size_t) startedWorkers++] = std::move (worker);
            }
        }
       #if JUCE_LINUX
        // A grant can be taken away behind the program's back (see
        // LinuxRealtime.h), so from here on the workers' scheduling is checked
        // before the device thread waits on them.
        workersWatchedForRealtime.store (startedWorkers > 0, std::memory_order_release);
       #endif
        renderWorkerCount.store (startedWorkers, std::memory_order_release);
    }

    void PlaybackEngine::maintainRealtimeWorkers()
    {
        if (! workersWatchedForRealtime.load (std::memory_order_acquire) || realtime::budgetWasExceeded())
            return;
        const auto now = juce::Time::getMillisecondCounter();
        if (now < realtimeRetryNotBefore)
            return;
        const int workerCount = renderWorkerCount.load (std::memory_order_acquire);
        for (int i = 0; i < workerCount; ++i)
        {
            const int threadId = renderWorkerThreadIds[(size_t) i].load (std::memory_order_acquire);
            if (realtime::threadIsRealtime (threadId))
                continue;
            if (! realtime::makeThreadRealtime (threadId, i + 1))
            {
                // Refused: leave the service alone for a while. Rendering
                // stays on the device thread meanwhile.
                realtimeRetryNotBefore = now + 5000;
                return;
            }
        }
    }

    void PlaybackEngine::runRenderWorker (int workerIndex)
    {
        // Floating-point denormal mode belongs to each thread; the device
        // callback's guard does not cover built-in DSP rendered by this worker.
        juce::ScopedNoDenormals noDenormals;

        for (;;)
        {
            const int job = renderJobNext.fetch_add (1, std::memory_order_acq_rel);
            if (job >= renderJobCount)
                break;
            renderJobInvoke (renderJobObject, renderJobTracks[job],
                             renderScratch[(size_t) workerIndex]);
            renderJobRemaining.fetch_sub (1, std::memory_order_release);
        }
        renderWorkersRemaining.fetch_sub (1, std::memory_order_release);
    }

    void PlaybackEngine::dispatchRenderLevel (const int* tracks, int count,
                                               void* jobObject,
                                               RenderJobInvoke invoke) noexcept
    {
        auto& audioScratch = renderScratch[(size_t) maxRenderWorkers];
        const int workerCount = renderWorkerCount.load (std::memory_order_acquire);
        // Workers promoted through RealtimeKit are put back to ordinary
        // scheduling if one of this program's realtime threads uses up its
        // run-time budget; from then on the device thread renders alone
        // rather than wait on them.
        // And if a scheduler service has quietly put them back to ordinary
        // priority, the same: maintainRealtimeWorkers() asks again from the
        // message thread, and the pool is used again once the grant is back.
        const bool workersUsable = ! workersWatchedForRealtime.load (std::memory_order_relaxed)
            || realtime::threadIsRealtime (renderWorkerThreadIds[0].load (std::memory_order_relaxed));
        const bool parallel = count > 1 && workerCount > 0
                           && multicoreEnabled.load (std::memory_order_relaxed)
                           && ! realtime::budgetWasExceeded()
                           && workersUsable;
        if (! parallel)
        {
            for (int i = 0; i < count; ++i)
                invoke (jobObject, tracks[i], audioScratch);
            return;
        }

        renderJobTracks = tracks;
        renderJobCount = count;
        renderJobObject = jobObject;
        renderJobInvoke = invoke;
        renderJobRemaining.store (count, std::memory_order_relaxed);
        // The device thread also participates, so a small level does not need
        // the entire pool's empty acknowledgements on its callback deadline.
        const int participatingWorkers = juce::jmin (workerCount, count - 1);
        renderWorkersRemaining.store (participatingWorkers, std::memory_order_relaxed);
        renderJobNext.store (0, std::memory_order_release);

        for (int i = 0; i < participatingWorkers; ++i)
            renderWorkers[(size_t) i]->wake();

        // The device thread participates instead of idling at the barrier.
        for (;;)
        {
            const int job = renderJobNext.fetch_add (1, std::memory_order_acq_rel);
            if (job >= renderJobCount)
                break;
            invoke (jobObject, tracks[job], audioScratch);
            renderJobRemaining.fetch_sub (1, std::memory_order_release);
        }
        while (renderJobRemaining.load (std::memory_order_acquire) != 0
               || renderWorkersRemaining.load (std::memory_order_acquire) != 0)
            juce::Thread::yield();

        lastParallelNodeCount.fetch_add (count, std::memory_order_relaxed);
    }

    void PlaybackEngine::prepare (double newSampleRate, int maxBlockSize)
    {
        stopRenderWorkers();
        renderWorkerStartFailed.store (false, std::memory_order_release);
        realtime::clearBudgetExceeded();   // a new device configuration gets a fresh try
        sampleRate = newSampleRate;
        preparedMaxBlockSize = maxBlockSize;

        // All graph buffers are allocated HERE — prepare runs before the
        // stream starts, the one moment allocation is allowed on this path.
        trackBuffers.resize ((size_t) maxTracks);
        preFaderBuffers.resize ((size_t) maxTracks);
        exportPreFaderBuffers.resize ((size_t) maxTracks);
        postFaderBuffers.resize ((size_t) maxTracks);
        sidechainBuffers.resize ((size_t) maxTracks);
        pluginAuxBuffers.resize ((size_t) maxTracks);
        pluginBusScratch.setSize (maxPluginBusChannels, maxBlockSize, false, false, true);
        pluginBusScratch.clear();
        pflBus.setSize (2, maxBlockSize, false, false, true);
        pflBus.clear();
        for (auto& b : trackBuffers)
            b.setSize (2, maxBlockSize);
        for (auto& b : preFaderBuffers)
            b.setSize (2, maxBlockSize);
        for (auto& b : exportPreFaderBuffers)
            b.setSize (2, maxBlockSize);
        for (auto& b : postFaderBuffers)
            b.setSize (2, maxBlockSize);
        for (auto& b : sidechainBuffers)
            b.setSize (2, maxBlockSize);
        for (auto& b : pluginAuxBuffers)
            b.setSize (maxPluginBusChannels, maxBlockSize);
        for (auto& scratch : renderScratch)
        {
            scratch.pluginBus.setSize (maxPluginBusChannels, maxBlockSize,
                                       false, false, true);
            scratch.midi.ensureSize (4096);
            scratch.release.ensureSize (4096);
            scratch.plugin.ensureSize (4096);
        }
        for (auto& held : instrumentHeld)
            held.clear();
        for (auto& held : audioFxHeld)
            held.clear();
        instrumentChainSignature.fill (0);
        audioTrackIdentities.fill (0);

        for (auto& b : externalMidiOutScratch)     { b.ensureSize (2048); b.clear(); }
        for (auto& b : externalMidiReleaseScratch) { b.ensureSize (1024); b.clear(); }
        for (auto& held : externalMidiHeld)        held.clear();
        externalMidiPortSeen.fill (-1);
        externalMidiChannelSeen.fill (0);
        externalMidiReleasePort.fill (-1);
        externalMidiReleaseChannel.fill (0);

        hardwareInputScratch.setSize (maxHardwareChannels, maxBlockSize, false, false, true);
        hardwareInputScratch.clear();
        hardwareInputCapturedChannels = 0;
        hardwareSendScratch.resize ((size_t) maxTracks);
        for (auto& b : hardwareSendScratch)
        {
            b.setSize (2, maxBlockSize);
            b.clear();
        }
        hardwareSendActive.fill (false);
        hwPingActive = false;
        hwPingEmitted = false;

        masterGain.reset (sampleRate, 0.03);
        masterGain.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (masterGainDb.load()));
        cueGain.reset (sampleRate, 0.03);
        cueGain.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (cueGainDb.load()));

        for (auto& g : trackGains) { g.reset (sampleRate, 0.03); g.setCurrentAndTargetValue (1.0f); }
        for (auto& p : trackPans)  { p.reset (sampleRate, 0.03); p.setCurrentAndTargetValue (0.0f); }
        for (auto& p : trackRightPans)
        {
            p.reset (sampleRate, 0.03);
            p.setCurrentAndTargetValue (1.0f);
        }
        for (auto& s : synths)     s.prepare (sampleRate, maxBlockSize);
        for (auto& trackStates : modFollowerStates)
            trackStates.fill (0.0f);
        liveNoteRoute.fill (-1);
        mpeConfigSeen.fill (0);
        mpeInstrumentSeen.fill (nullptr);

        // K-weighting (approx BS.1770): a high-shelf pre-filter + a high-pass.
        for (int ch = 0; ch < 2; ++ch)
        {
            kShelf[(size_t) ch].makeHighShelf (sampleRate, 1500.0f, 4.0f);
            kHpf[(size_t) ch].makeHighpass (sampleRate, 38.0f, 0.5f);
        }
        vuCoefficient = std::exp (-1.0 / (0.0452 * sampleRate));
        resetLoudnessState();

        midiScratch.ensureSize (4096);
        pdcRings.resize ((size_t) maxTracks);
        for (auto& ring : pdcRings)
        {
            ring.setSize (4, maxPdcSamples);
            ring.clear();
        }
        pdcWritePos.fill (0);
        pdcValidSamples.fill (0);

        // Record ring: 8 seconds of every supported device input. The message
        // thread drains it ~30 times a second, so this is two orders of
        // magnitude of headroom. Keeping one multi-channel ring means the
        // callback copies each hardware input once even when many tracks arm it.
        const int ringSize = (int) (sampleRate * 8.0);
        recordRing.setSize (maxRecordInputChannels, ringSize);
        recordFifo.setTotalSize (ringSize);
        monitorScratch.setSize (2, maxBlockSize);
        for (auto& monitor : monitorTrackBuffers)
            monitor.setSize (2, maxBlockSize);
        // Internal lanes are already bounded to eight stereo targets. Four
        // seconds still gives the 30 Hz UI drain over a hundred missed ticks,
        // while avoiding another device-input-sized allocation at 192 kHz.
        const int resampleRingSize = (int) (sampleRate * 4.0);
        resampleRing.setSize (maxResampleTargets * 2, resampleRingSize);
        resampleFifo.setTotalSize (resampleRingSize);

        // Metronome ticks, pre-rendered here so process() just reads samples.
        // Each tick = a 2ms noise transient (the "stick") + two damped partials
        // (the "body"), tanh-rounded — solid and musical, not a thin sine beep.
        auto renderTick = [this] (juce::AudioBuffer<float>& buf, double f1, double f2)
        {
            const int n = (int) std::ceil (0.045 * sampleRate);
            buf.setSize (1, n);
            auto* d = buf.getWritePointer (0);
            juce::Random rng (0x71C7);
            for (int i = 0; i < n; ++i)
            {
                const double t = (double) i / sampleRate;
                const double envBody  = std::exp (-t * 90.0);    // ~35ms body
                const double envNoise = std::exp (-t * 900.0);   // ~2ms transient
                const double body  = 0.60 * std::sin (juce::MathConstants<double>::twoPi * f1 * t)
                                   + 0.35 * std::sin (juce::MathConstants<double>::twoPi * f2 * t);
                const double noise = (rng.nextDouble() * 2.0 - 1.0) * 0.5;
                d[i] = (float) (std::tanh ((body * envBody + noise * envNoise) * 1.4) * 0.30);
            }
            for (int i = juce::jmax (0, n - 32); i < n; ++i)      // declick the tail
                d[i] *= (float) (n - 1 - i) / 32.0f;
        };
        renderTick (clickDown, 1567.98, 2349.32);   // downbeat: G6 + D7 (brighter)
        renderTick (clickOff,  1046.50, 1567.98);   // offbeat:  C6 + G6
        renderTick (clickSubdivision, 783.99, 1174.66); // quieter/lower pulse between beats

        // Clip launcher: idle state everywhere.
        for (int t = 0; t < maxTracks; ++t)
        {
            lReq[(size_t) t].store (kLNone);
            lPlayingA[(size_t) t].store (kLNone);
            lQueuedA[(size_t) t].store (kLNone);
            lPosA[(size_t) t].store (0.0f);
            lPlaying[(size_t) t] = kLNone;
            lQueued[(size_t) t]  = kLNone;
            lPosSamples[(size_t) t] = 0.0;
            lNoteCursor[(size_t) t] = 0;
            lCcCursor[(size_t) t] = 0;
            lLoopRepetition[(size_t) t] = 0;
            lFollowLoopCount[(size_t) t] = 0;
            lFollowSequence[(size_t) t] = 0;
            lPreviousFired[(size_t) t] = false;
            lConditionGroup[(size_t) t] = -1;
            lConditionGroupFired[(size_t) t] = false;
            lConditionPass[(size_t) t] = -1;
        }
    }

    void PlaybackEngine::setState (std::unique_ptr<EngineState> state)
    {
        publishedMasterOutputLatency.store (state != nullptr ? juce::jmax (0, state->masterOutputLatencySamples) : 0,
                                            std::memory_order_release);
        bool hasParallelLevel = false;
        bool timingLayoutChanged = state == nullptr
            ? publishedTimingTrackCount != 0
            : publishedTimingTrackCount != (int) state->tracks.size();
        if (state != nullptr)
        {
            const int timingCount = juce::jmin (maxTracks, (int) state->tracks.size());
            for (int i = 0; i < timingCount; ++i)
            {
                const auto& track = state->tracks[(size_t) i];
                timingLayoutChanged = timingLayoutChanged
                    || publishedTimingDelays[(size_t) i] != track.pdcDelaySamples
                    || publishedTimingIdentities[(size_t) i] != track.timingIdentity;
                publishedTimingDelays[(size_t) i] = track.pdcDelaySamples;
                publishedTimingIdentities[(size_t) i] = track.timingIdentity;
            }
            publishedTimingTrackCount = (int) state->tracks.size();

            for (const auto& level : state->renderLevels)
                hasParallelLevel = hasParallelLevel || level.size() > 1;

            // A direct post-track bounce contains upstream + insert latency and
            // this track's PDC padding. Use the graph's computed post-fader
            // capture latency when present (so buses/returns include upstream
            // feeders), falling back to local PDC + insert latency for direct
            // pre-fader taps or hand-built test snapshots.
            const int tap = exportTrackTap.load (std::memory_order_relaxed);
            if (tap >= 0 && tap < (int) state->tracks.size())
            {
                const bool preFader = exportTrackTapPreFader.load (std::memory_order_relaxed);
                const auto& tapTrack = state->tracks[(size_t) tap];
                int latency = 0;
                if (! preFader && tapTrack.captureLatencySamples > 0)
                {
                    latency = tapTrack.captureLatencySamples;
                }
                else
                {
                    latency = preFader ? 0 : tapTrack.pdcDelaySamples;
                    for (const auto& slot : tapTrack.plugins)
                        if (! slot.bypassed && slot.isValid())
                            latency += slot.getLatencySamples();
                }
                exportTrackTapLatency.store (latency, std::memory_order_relaxed);
            }
        }
        else
        {
            publishedTimingTrackCount = 0;
        }

        // Snapshot publication is a message-thread operation, so this is the
        // safe place to create workers. The audio callback never allocates or
        // starts threads, and small/serial graphs pay no pool lifecycle cost.
        if (hasParallelLevel
            && renderWorkerCount.load (std::memory_order_acquire) == 0
            && ! renderWorkerStartFailed.load (std::memory_order_acquire)
            && preparedMaxBlockSize > 0
            && multicoreEnabled.load (std::memory_order_relaxed))
            startRenderWorkers (preparedMaxBlockSize);

        exchange.publish (std::move (state));
        // A changed graph may reuse a track slot with a different delay. The
        // callback invalidates old ring history without clearing megabytes of
        // memory on the realtime thread.
        if (timingLayoutChanged)
            timingDelayResetRequested.store (true, std::memory_order_release);
    }

    void PlaybackEngine::setMonitorInputRoutes (
        const std::vector<MonitorInputRoute>& routes) noexcept
    {
        int count = 0;
        for (const auto& route : routes)
        {
            if (count >= maxTracks)
                break;
            const int width = route.numChannels == 1 ? 1 : 2;
            const int first = juce::jlimit (0, maxRecordInputChannels - width,
                                            route.firstChannel);
            const int dest = juce::jlimit (-1, maxTracks - 1, route.destTrackIndex);
            // Low byte = first channel; bit 8 = stereo; bits 9..15 = destination
            // track + 1 (zero means no processed-path destination). Atomics
            // avoid a torn route if the user changes input while audio runs.
            monitorRouteA[(size_t) count++].store (
                first | (width == 2 ? 0x100 : 0) | ((dest + 1) << 9),
                std::memory_order_relaxed);
        }
        monitorRouteCountA.store (count, std::memory_order_release);
    }

    void PlaybackEngine::captureInput (const juce::AudioBuffer<float>& buffer)
    {
        const int numSamples = buffer.getNumSamples();

        // Snapshot raw hardware input channels for hardware audio inserts and
        // round-trip Ping measurement before process() clears the shared buffer.
        const int hwChannels = juce::jmin (buffer.getNumChannels(),
                                           hardwareInputScratch.getNumChannels());
        const int hwSamples = juce::jmin (numSamples,
                                          hardwareInputScratch.getNumSamples());
        for (int ch = 0; ch < hwChannels; ++ch)
            hardwareInputScratch.copyFrom (ch, 0, buffer, ch, 0, hwSamples);
        for (int ch = hwChannels; ch < hardwareInputCapturedChannels; ++ch)
            if (ch < hardwareInputScratch.getNumChannels())
                hardwareInputScratch.clear (ch, 0, hwSamples);
        hardwareInputCapturedChannels = hwChannels;

        // Claim the current take generation before doing any FIFO work. Stop
        // invalidates that generation and waits for claimed writers; a writer
        // that lost the race rechecks and simply skips the old block.
        const auto observedGeneration = recordingGeneration.load (std::memory_order_acquire);
        bool claimedRecordWriter = false;
        bool recordingRaw = false;
        if (recording.load (std::memory_order_acquire))
        {
            recordIoWriters.fetch_add (1, std::memory_order_acq_rel);
            claimedRecordWriter = true;
            recordingRaw = recording.load (std::memory_order_acquire)
                && recordingGeneration.load (std::memory_order_acquire)
                    == observedGeneration;
        }

        // A fresh record press re-arms auto-punch (one pass per take).
        if (recordingRaw && ! wasRecordingRaw)
            punchDone = false;
        wasRecordingRaw = recordingRaw;

        // Honour a pending seek that has not yet been consumed by process()
        // (captureInput runs immediately before process() in the audio callback),
        // so auto-punch windows, loop boundary markers and recordStartSample
        // align with the requested seek position rather than the stale pre-seek one.
        const double pendingSeek = seekRequest.load (std::memory_order_acquire);
        const juce::int64 effectivePlayheadSamples = pendingSeek >= 0.0
            ? (juce::int64) std::llround (pendingSeek * sampleRate)
            : playheadSamples;

        // Auto-punch: only capture while the playhead is inside the punch region,
        // and only on the first pass through it.
        bool inPunch = true;
        if (punchOn.load())
        {
            const double t = (double) effectivePlayheadSamples / sampleRate;
            inPunch = (t >= punchStartSec.load() && t < punchEndSec.load());
        }

        const bool rec = recordingRaw && ! inCountIn.load()        // don't capture the pre-roll
                       && (! punchOn.load() || (inPunch && ! punchDone));
        const bool cal = calibrating.load();
        const bool bounce = realtimeBounceCapture.load (std::memory_order_acquire);
        captureRecordBlock = rec;
        captureRecordGeneration = observedGeneration;
        recordCaptureActive.store (rec, std::memory_order_release);

        // process() performs a block-granular cycle wrap after captureInput().
        // Therefore a callback whose current position has reached the loop end
        // is already the first input block of the next pass. Mark its source
        // offset before writing it; the message thread later turns these fixed
        // markers into offset clips over one uninterrupted WAV.
        if (rec && playing.load (std::memory_order_relaxed)
            && loopOn.load (std::memory_order_relaxed)
            && ! punchOn.load (std::memory_order_relaxed)
            && loopEndSec.load (std::memory_order_relaxed)
                   > loopStartSec.load (std::memory_order_relaxed)
            && effectivePlayheadSamples >= (juce::int64) std::llround (
                   loopEndSec.load (std::memory_order_relaxed) * sampleRate))
        {
            const auto captured = recordCapturedSamples.load (std::memory_order_relaxed);
            if (captured > 0)
            {
                const int index = recordLoopBoundaryCount.load (std::memory_order_relaxed);
                if (index < maxRecordLoopBoundaries)
                {
                    recordLoopBoundaries[(size_t) index].store (
                        captured, std::memory_order_relaxed);
                    recordLoopBoundaryCount.store (index + 1, std::memory_order_release);
                }
                else
                {
                    recordOverflowed.store (true, std::memory_order_relaxed);
                }
            }
        }

        // Calibration capture shares the record ring; its counter starts at
        // zero in the same callback that begins capturing, which is what makes
        // the burst-position arithmetic exact.
        if (cal && ! wasCalibrating)
            calCounter = 0;
        wasCalibrating = cal;

        if (monitorInput.load())
        {
            monitorScratch.clear();
            for (auto& monitor : monitorTrackBuffers)
                monitor.clear();
            const bool direct = lowLatencyMonitoring.load (std::memory_order_relaxed);
            const int routeCount = monitorRouteCountA.load (std::memory_order_acquire);
            for (int r = 0; r < routeCount; ++r)
            {
                const int encoded = monitorRouteA[(size_t) r].load (std::memory_order_relaxed);
                const int first   = encoded & 0xff;
                const bool stereo = (encoded & 0x100) != 0;
                const int dest = ((encoded >> 9) & 0x7f) - 1;
                if (first >= buffer.getNumChannels())
                    continue;

                // The direct path represents physical inputs, not tracks: two
                // armed tracks sharing one jack must not double it. We keep a
                // direct scratch even in processed mode for count-in, when the
                // frozen graph is deliberately parked.
                bool duplicatePhysical = false;
                for (int prior = 0; prior < r; ++prior)
                    if ((monitorRouteA[(size_t) prior].load (std::memory_order_relaxed)
                         & 0x1ff) == (encoded & 0x1ff))
                        duplicatePhysical = true;

                auto addRoute = [&] (juce::AudioBuffer<float>& target,
                                     bool directPath) noexcept
                {
                    if (stereo)
                    {
                        target.addFrom (0, 0, buffer, first, 0, numSamples);
                        if (first + 1 < buffer.getNumChannels())
                            target.addFrom (1, 0, buffer, first + 1, 0, numSamples);
                    }
                    else
                    {
                        // Processed monitoring enters before the track panner,
                        // so mono duplicates at unity like mono-clip playback.
                        const float gain = directPath ? 0.70710678f : 1.0f;
                        target.addFrom (0, 0, buffer, first, 0, numSamples, gain);
                        target.addFrom (1, 0, buffer, first, 0, numSamples, gain);
                    }
                };

                if (! duplicatePhysical)
                    addRoute (monitorScratch, true);
                if (! direct && dest >= 0 && dest < maxTracks)
                    addRoute (monitorTrackBuffers[(size_t) dest], false);
            }
        }

        if (rec || cal || bounce)
        {
            // Latch the timeline position of the first recorded sample.
            if (rec && ! wasRecording)
                recordStartSample.store (effectivePlayheadSamples);

            int start1, size1, start2, size2;
            recordFifo.prepareToWrite (numSamples, start1, size1, start2, size2);

            if (size1 + size2 < numSamples)
            {
                // Ring full — the UI thread stalled for many seconds. Drop the
                // block (never wait here) and let the UI surface the problem.
                recordOverflowed.store (true);
            }
            else
            {
                for (int ch = 0; ch < maxRecordInputChannels; ++ch)
                {
                    if (ch < buffer.getNumChannels())
                    {
                        if (size1 > 0) recordRing.copyFrom (ch, start1, buffer, ch, 0, size1);
                        if (size2 > 0) recordRing.copyFrom (ch, start2, buffer, ch, size1, size2);
                    }
                    else
                    {
                        if (size1 > 0) recordRing.clear (ch, start1, size1);
                        if (size2 > 0) recordRing.clear (ch, start2, size2);
                    }
                }
                recordFifo.finishedWrite (size1 + size2);
                if (rec)
                    recordCapturedSamples.fetch_add (size1 + size2,
                                                     std::memory_order_relaxed);
            }
        }

        // Punch-out: were capturing under punch, now left the region — latch so a
        // later loop pass can't append a second take to the same recording.
        if (punchOn.load() && wasRecording && ! inPunch)
            punchDone = true;

        wasRecording = rec;
        if (claimedRecordWriter)
            recordIoWriters.fetch_sub (1, std::memory_order_release);
    }

    int PlaybackEngine::popRecorded (juce::AudioBuffer<float>& dest)
    {
        const int wanted = juce::jmin (dest.getNumSamples(), recordFifo.getNumReady());
        if (wanted <= 0)
            return 0;

        int start1, size1, start2, size2;
        recordFifo.prepareToRead (wanted, start1, size1, start2, size2);

        const int channels = juce::jmin (dest.getNumChannels(), maxRecordInputChannels);
        for (int ch = 0; ch < channels; ++ch)
        {
            if (size1 > 0) dest.copyFrom (ch, 0,     recordRing, ch, start1, size1);
            if (size2 > 0) dest.copyFrom (ch, size1, recordRing, ch, start2, size2);
        }

        recordFifo.finishedRead (size1 + size2);
        return size1 + size2;
    }

    int PlaybackEngine::popResampled (juce::AudioBuffer<float>& dest)
    {
        const int wanted = juce::jmin (dest.getNumSamples(), resampleFifo.getNumReady());
        if (wanted <= 0)
            return 0;

        int start1, size1, start2, size2;
        resampleFifo.prepareToRead (wanted, start1, size1, start2, size2);
        const int channels = juce::jmin (dest.getNumChannels(), maxResampleTargets * 2);
        for (int ch = 0; ch < channels; ++ch)
        {
            if (size1 > 0) dest.copyFrom (ch, 0,     resampleRing, ch, start1, size1);
            if (size2 > 0) dest.copyFrom (ch, size1, resampleRing, ch, start2, size2);
        }
        resampleFifo.finishedRead (size1 + size2);
        return size1 + size2;
    }

    void PlaybackEngine::process (juce::AudioBuffer<float>& buffer,
                                  juce::AudioBuffer<float>* cueOutput,
                                  juce::AudioBuffer<float>* deviceOutput,
                                  int mainOffset,
                                  int cueOffset)
    {
        // Flush denormals to zero for the whole callback — quiet tails (reverb
        // decay, ringing filters) otherwise hit the CPU's slow denormal path.
        juce::ScopedNoDenormals noDenormals;

        // Performance measurement brackets the whole callback (see the tail of
        // this function). Ticks only - no allocation, no locking.
        const juce::int64 startTicks = juce::Time::getHighResolutionTicks();

        buffer.clear();
        diskMissThisBlock = false;
        diskProtectionThisBlock.store (0, std::memory_order_relaxed);
        if (cueOutput != nullptr)
            cueOutput->clear();
        pflBus.clear();

        // Consume a pending seek exactly once. The new position is published
        // before the request clears, so a reader never sees the old one in
        // between; a request that arrives meanwhile is kept for the next block.
        bool positionJumped = false;
        if (double t = seekRequest.load(); t >= 0.0)
        {
            playheadSamples = (juce::int64) std::llround (t * sampleRate);
            playheadSeconds.store (t);
            seekRequest.compare_exchange_strong (t, -1.0);
            pdcValidSamples.fill (0);
            positionJumped = true;
        }

        const auto* state = exchange.acquire();
        const bool offline = offlineRendering.load (std::memory_order_acquire);
        if (offline && state != nullptr && ! state->vocalRendersReady)
        {
            // Fail closed if a source/edit changes after export preflight.
            // Atomic flag only: no waiting, loading or rendering in process().
            offlineSourceFailure.store (true, std::memory_order_release);
            return;
        }
        const auto offlineSerial = offlinePassSerial.load (std::memory_order_acquire);
        if (timingDelayResetRequested.exchange (false, std::memory_order_acq_rel))
            pdcValidSamples.fill (0);
        const bool  isPlaying   = playing.load();
        // The first block of each offline pass. A render begins with stop and
        // play but no block between them, so the transport alone cannot tell
        // one pass from the next.
        const bool offlinePassStarted = offline && offlineSerial != smootherOfflineSerial;
        // The first live block after a render. A render ends wherever it was
        // asked to, often inside held notes; stopping there only released
        // them, so their tails played on the live output (and fed the meters)
        // after an export or an agent's analysis. Hand the engine back silent.
        const bool offlineJustEnded = ! offline && previousBlockOffline;
        previousBlockOffline = offline;
        if (offlinePassStarted)
        {
            for (auto& filters : inputHp)
                for (auto& f : filters)
                    f.reset();
            inputHpHz.fill (0.0f);
            for (auto& trackStates : modFollowerStates)
                trackStates.fill (0.0f);
        }
        // A transport/render start has no previous sample to glide from.
        // Start at the authored values, not ramps left by a previous project
        // or unity/centre defaults from prepare(). Mid-play edits still ramp.
        const bool initialiseMixSmoothers = (isPlaying && ! wasPlaying) || offlinePassStarted;
        if (offline)
            smootherOfflineSerial = offlineSerial;
        const int   numSamples  = buffer.getNumSamples();
        const int   numChannels = buffer.getNumChannels();
        const bool fullInputMonitoring = ! offline
                                      && monitorInput.load (std::memory_order_relaxed)
                                      && ! lowLatencyMonitoring.load (std::memory_order_relaxed);

        // ── Count-in / pre-roll ──────────────────────────────────────────────
        // Begin a requested pre-roll: clicks lead up to the (frozen) start.
        if (const int bars = countInStartReq.exchange (0); bars > 0)
        {
            const double posSec = (double) playheadSamples / sampleRate;
            const double quarter = state != nullptr ? state->tempoMap.toQuarters (posSec)
                                                    : posSec * bpm.load() / 60.0;
            const double tempo = state != nullptr ? state->tempoMap.bpmAtQuarter (quarter)
                                                  : juce::jmax (1.0, bpm.load());
            const auto sig = state != nullptr ? state->timeSignatureMap.atQuarter (quarter)
                                              : music::TimeSig { juce::jmax (1, tsNum.load()),
                                                                 tsDen.load() < 1 ? 4 : tsDen.load() };
            const double barSec = (60.0 / tempo) * 4.0 / (double) sig.den * (double) sig.num;
            countInLeft = (int) juce::roundToInt (bars * barSec * sampleRate);
            countInPos  = playheadSamples - (juce::int64) countInLeft;
        }
        // While counting in: metronome only, transport frozen, nothing recorded
        // (captureInput is gated by inCountIn). Clamp the final block to
        // countInLeft so countInPos never crosses playheadSamples and fires
        // bar 1's downbeat click early.
        if (! offline && inCountIn.load() && isPlaying)
        {
            auto& clickTarget = metronomeToCue.load (std::memory_order_relaxed)
                                    && cueOutput != nullptr ? *cueOutput : buffer;
            const int clickSamples = juce::jmin (numSamples, juce::jmax (0, countInLeft));
            if (clickSamples > 0)
                renderMetronome (clickTarget, clickSamples, countInPos, state, true);
            // Keep the performer audible during pre-roll. The graph is parked
            // while the playhead is frozen, so this brief path is necessarily
            // direct even when processed monitoring is selected.
            if (monitorInput.load (std::memory_order_relaxed))
                for (int ch = 0; ch < numChannels; ++ch)
                    buffer.addFrom (ch, 0, monitorScratch, juce::jmin (ch, 1),
                                    0, numSamples);
            countInPos  += clickSamples;
            countInLeft -= clickSamples;
            if (countInLeft <= 0)
            {
                inCountIn.store (false);
                lastClickPulse = -1;
            }
            playheadSeconds.store ((double) playheadSamples / sampleRate);   // pinned at the start
            captureRecordBlock = false;
            return;
        }

        // Loop/cycle: wrap the playhead to the region start (block-granular).
        if (isPlaying && loopOn.load())
        {
            const double s0 = loopStartSec.load(), s1 = loopEndSec.load();
            if (s1 > s0 && playheadSamples >= (juce::int64) juce::roundToInt (s1 * sampleRate))
            {
                playheadSamples = (juce::int64) juce::roundToInt (s0 * sampleRate);
                positionJumped = true;
            }
        }

        // Where playback, a render, a seek, or a loop wrap starts, notes that
        // began earlier and are still held there are started too (note chase).
        const bool chaseHeldNotes = isPlaying && (initialiseMixSmoothers || positionJumped);

        // Refresh the play-head for hosted plugins (tempo + position).
        {
            const double posSec = (double) playheadSamples / sampleRate;
            const double quarter = state != nullptr ? state->tempoMap.toQuarters (posSec)
                                                    : posSec * bpm.load() / 60.0;
            const double tempo = state != nullptr ? state->tempoMap.bpmAtQuarter (quarter)
                                                  : bpm.load();
            const auto meter = state != nullptr ? state->timeSignatureMap.atQuarter (quarter)
                                                : music::TimeSig { tsNum.load(), tsDen.load() };
            auto& pi = enginePlayHead.info;
            pi.setBpm (tempo);
            pi.setTimeSignature (juce::AudioPlayHead::TimeSignature {
                meter.num, meter.den });
            pi.setTimeInSamples (playheadSamples);
            pi.setTimeInSeconds (posSec);
            pi.setPpqPosition (quarter);
            if (state != nullptr)
            {
                const auto bb = state->timeSignatureMap.toBarBeatAtQuarter (quarter);
                pi.setBarCount ((juce::int64) juce::jmax (0, bb.bar - 1));
                pi.setPpqPositionOfLastBarStart (
                    state->timeSignatureMap.barStartAtOrBefore (quarter));
            }
            pi.setIsPlaying (isPlaying);
        }

        float masterDb = masterGainDb.load (std::memory_order_relaxed);
        if (state != nullptr)
        {
            const double masterTime = (double) playheadSamples / sampleRate;
            if (! state->masterGainAuto.empty())
                masterDb = automation::evaluate (state->masterGainAuto, masterTime);
            if (! state->masterGainTrimAuto.empty())
                masterDb += automation::evaluate (state->masterGainTrimAuto, masterTime);
        }
        masterGain.setTargetValue (juce::Decibels::decibelsToGain (
            juce::jlimit (-60.0f, 6.0f, masterDb)));
        if (initialiseMixSmoothers)
            masterGain.setCurrentAndTargetValue (masterGain.getTargetValue());
        cueGain.setTargetValue (juce::Decibels::decibelsToGain (cueGainDb.load()));

        // Live MIDI from keyboard/controller: batch this block's events; they
        // go to the target track's instrument plugin if it has one, else to
        // its built-in synth.
        const int target = liveTarget.load();
        liveBatchCount = 0;
        if (offline)
        {
            // An offline render is the arrangement, not whatever a controller
            // happens to send while it runs: drop live events instead of
            // baking them into the file (or bursting them out afterwards).
            // The render began with a stop, which already ended held notes.
            liveFifo.finishedRead (liveFifo.getNumReady());
        }
        else
        {
            int s1, n1, s2, n2;
            liveFifo.prepareToRead (liveFifo.getNumReady(), s1, n1, s2, n2);
            for (int i = 0; i < n1 && liveBatchCount < (int) liveBatch.size(); ++i)
                liveBatch[(size_t) liveBatchCount++] = liveEvents[(size_t) (s1 + i)];
            for (int i = 0; i < n2 && liveBatchCount < (int) liveBatch.size(); ++i)
                liveBatch[(size_t) liveBatchCount++] = liveEvents[(size_t) (s2 + i)];
            liveFifo.finishedRead (n1 + n2);
        }

        // The instrument plugin (if any) of an arbitrary track in the snapshot.
        auto hasInstrumentSlotOf = [&] (int trackIdx) -> bool
        {
            if (state == nullptr || trackIdx < 0 || trackIdx >= (int) state->tracks.size())
                return false;
            for (const auto& slot : state->tracks[(size_t) trackIdx].plugins)
                if (slot.stage == PluginStage::instrument && slot.isValid())
                    return true;
            return false;
        };
        auto instrumentSlotOf = [&] (int trackIdx) -> const PluginSlot*
        {
            if (state == nullptr || trackIdx < 0 || trackIdx >= (int) state->tracks.size())
                return nullptr;
            for (const auto& slot : state->tracks[(size_t) trackIdx].plugins)
                if (slot.stage == PluginStage::instrument && ! slot.bypassed && slot.isValid())
                    return &slot;
            return nullptr;
        };
        auto instrumentOf = [&] (int trackIdx) -> juce::AudioProcessor*
        {
            if (const auto* slot = instrumentSlotOf (trackIdx))
                return slot->instance.get();
            return nullptr;
        };
        auto appendMpeSetup = [&] (int trackIdx, juce::AudioProcessor* instrument,
                                   juce::MidiBuffer& midi)
        {
            if (state == nullptr || instrument == nullptr || trackIdx < 0
                || trackIdx >= (int) state->tracks.size())
                return;
            const auto& voice = state->tracks[(size_t) trackIdx];
            const auto previous = mpeConfigSeen[(size_t) trackIdx];
            if (voice.mpeConfig == 0)
            {
                if (previous != 0 && mpeInstrumentSeen[(size_t) trackIdx] == instrument)
                    for (const auto& msg : voice.mpeClear)
                        midi.addEvent (msg, 0);
                mpeConfigSeen[(size_t) trackIdx] = 0;
                mpeInstrumentSeen[(size_t) trackIdx] = instrument;
                return;
            }
            if (previous == voice.mpeConfig
                && mpeInstrumentSeen[(size_t) trackIdx] == instrument)
                return;
            for (const auto& msg : voice.mpeSetup)
                midi.addEvent (msg, 0);
            mpeConfigSeen[(size_t) trackIdx] = voice.mpeConfig;
            mpeInstrumentSeen[(size_t) trackIdx] = instrument;
        };
        // Resolve a ROUTE per event: note-ons go to the current target, but
        // note-offs follow the per-pitch table to whichever track received the
        // matching on. Otherwise, switching the target track while a key is
        // held sends the off to the NEW track and the old one keeps a stuck
        // note until Panic.
        for (int i = 0; i < liveBatchCount; ++i)
        {
            const auto& e = liveBatch[(size_t) i];
            const auto msg = e.message();
            int route = target;
            if (msg.isNoteOnOrOff())
            {
                const size_t key = (size_t) ((msg.getChannel() - 1) * 128 + msg.getNoteNumber());
                if (msg.isNoteOn())
                    liveNoteRoute[key] = target;
                else if (liveNoteRoute[key] >= 0)
                {
                    route = liveNoteRoute[key];
                    liveNoteRoute[key] = -1;
                }
            }
            else if (msg.getChannel() >= 1 && msg.getChannel() <= 16)
            {
                // MPE expression follows the held member-channel voice even if
                // the user changes the selected track mid-gesture.
                const size_t base = (size_t) (msg.getChannel() - 1) * 128u;
                for (size_t note = 0; note < 128; ++note)
                    if (liveNoteRoute[base + note] >= 0)
                    {
                        route = liveNoteRoute[base + note];
                        break;
                    }
            }
            liveBatchRoute[(size_t) i] = route;
        }

        // Built-in synth events (routed MIDI track has no instrument plugin slot,
        // bypassed or otherwise). Ons land on the target; strays offs land
        // wherever their on went.
        for (int i = 0; i < liveBatchCount; ++i)
        {
            const auto& e = liveBatch[(size_t) i];
            const int   rt = liveBatchRoute[(size_t) i];
            if (rt < 0 || rt >= maxTracks || hasInstrumentSlotOf (rt))
                continue;
            if (state != nullptr && (rt >= (int) state->tracks.size()
                                     || ! state->tracks[(size_t) rt].isMidi
                                     || state->tracks[(size_t) rt].externalMidiPort >= 0))
                continue;
            const auto msg = e.message();
            if (msg.isNoteOn())
                synths[(size_t) rt].noteOn (msg.getNoteNumber(), msg.getFloatVelocity(),
                                            -1, 0, msg.getChannel());
            else if (msg.isNoteOff())
                synths[(size_t) rt].noteOff (msg.getNoteNumber(), msg.getChannel());
            else
                synths[(size_t) rt].handleController (msg);
        }

        // Stopping (or an explicit panic) cuts every scheduled voice and flushes
        // instrument notes. Panic also sends all-sound-off for an immediate cut.
        // An offline pass starts from silence the same way, whatever the last
        // render or playback left sounding: its notes and release tails would
        // otherwise leak into this render's first seconds.
        const bool panicNow = panicRequested.exchange (false);
        const bool cutSound = panicNow || offlinePassStarted || offlineJustEnded;
        const bool flushPluginsOnCut = (wasPlaying && ! isPlaying) || cutSound;
        const bool releaseHeldOnJump = positionJumped && isPlaying && ! flushPluginsOnCut;
        // Effects start each pass clean too: a reverb or delay tail, or a
        // compressor's gain, left by the last render or by playback would
        // otherwise sound in this one (silent stems were not silent, and each
        // stem depended on the one rendered before it). This is the render
        // thread; nothing here runs on the device's.
        if (offlinePassStarted && state != nullptr)
            resetPluginStates (*state);
        if (flushPluginsOnCut)
        {
            for (auto& s : synths)
            {
                if (cutSound)
                    s.reset();
                else
                    s.allNotesOff();
            }
            for (auto& offs : pendingOffs)
                for (auto& o : offs)
                    o.note = -1;
            liveNoteRoute.fill (-1);   // every held note was just cut
        }
        else if (releaseHeldOnJump)
        {
            for (auto& s : synths)
                s.allNotesOff();
            for (auto& offs : pendingOffs)
                for (auto& o : offs)
                    o.note = -1;
        }
        wasPlaying = isPlaying;

        if (state == nullptr)
        {
            // There is no graph to route through yet. Keep only the built-in
            // live instrument usable during initialisation; once a snapshot is
            // present, stopped live playing follows the normal graph below so
            // MIDI effects, audio inserts, faders, sends and Master processing
            // remain audible exactly as they are during transport playback.
            if (target >= 0 && target < maxTracks && instrumentOf (target) == nullptr)
                synths[(size_t) target].render (buffer, numSamples);

            masterGain.skip (numSamples);
            cueGain.skip (numSamples);
            for (auto& peak : trackPeaks) peak.store (0.0f);
            for (auto& r : trackRms)      r.store (0.0f);
            masterPeak.store (0.0f);
            masterPeakL.store (0.0f);
            masterPeakR.store (0.0f);
            if (! offline)
            {
                renderPreview (buffer);   // audition works while stopped, too

                if (monitorInput.load())  // …and so does direct input monitoring
                    for (int ch = 0; ch < numChannels; ++ch)
                        buffer.addFrom (ch, 0, monitorScratch, juce::jmin (ch, 1), 0, numSamples);

                renderCalibrationBurst (buffer);   // calibration runs while stopped
                processHardwarePing (deviceOutput, mainOffset, numChannels,
                                     cueOutput, cueOffset, numSamples);
            }
            updateLoudness (buffer, numSamples);
            clickSample = -1; lastClickPulse = -1;   // no metronome while stopped

            // Launcher voices stop with the transport (they ride the bar clock).
            for (int t = 0; t < maxTracks; ++t)
                if (lPlaying[(size_t) t] != kLNone || lQueued[(size_t) t] != kLNone)
                {
                    lPlaying[(size_t) t] = kLNone;
                    lQueued[(size_t) t]  = kLNone;
                    lPosSamples[(size_t) t] = 0.0;
                    lNoteCursor[(size_t) t] = 0;
                    lCcCursor[(size_t) t] = 0;
                    lLoopRepetition[(size_t) t] = 0;
                    lFollowLoopCount[(size_t) t] = 0;
                    lFollowSequence[(size_t) t] = 0;
                    lPreviousFired[(size_t) t] = false;
                    lConditionGroup[(size_t) t] = -1;
                    lConditionGroupFired[(size_t) t] = false;
                    lConditionPass[(size_t) t] = -1;
                    lPlayingA[(size_t) t].store (kLNone);
                    lQueuedA[(size_t) t].store (kLNone);
                    lPosA[(size_t) t].store (0.0f);
                }
            playheadSeconds.store ((double) playheadSamples / sampleRate);
            captureRecordBlock = false;
            return;
        }

        // Stopped live instruments and processed monitoring use the normal
        // graph. The launcher itself still follows transport, so clear any
        // stopped slots before rendering that graph.
        if (! isPlaying)
            for (int t = 0; t < maxTracks; ++t)
                if (lPlaying[(size_t) t] != kLNone || lQueued[(size_t) t] != kLNone)
                {
                    lPlaying[(size_t) t] = kLNone;
                    lQueued[(size_t) t]  = kLNone;
                    lPosSamples[(size_t) t] = 0.0;
                    lNoteCursor[(size_t) t] = 0;
                    lCcCursor[(size_t) t] = 0;
                    lLoopRepetition[(size_t) t] = 0;
                    lFollowLoopCount[(size_t) t] = 0;
                    lFollowSequence[(size_t) t] = 0;
                    lPreviousFired[(size_t) t] = false;
                    lConditionGroup[(size_t) t] = -1;
                    lConditionGroupFired[(size_t) t] = false;
                    lConditionPass[(size_t) t] = -1;
                    lPlayingA[(size_t) t].store (kLNone);
                    lQueuedA[(size_t) t].store (kLNone);
                    lPosA[(size_t) t].store (0.0f);
                }

        const double blockStartSec = (double) playheadSamples / sampleRate;
        const int trackCount = juce::jmin ((int) state->tracks.size(), maxTracks);

        // Transport-derived modulation inputs are evaluated once per block,
        // at the same granularity as automation. Followers are filled later,
        // once the track input stage has produced its pre-insert signal.
        const double blockQuarter = state->tempoMap.toQuarters (blockStartSec);
        constexpr float gainModRangeDb = 12.0f;   // depth 1.0 → ±12 dB of swing

        // Every buffer that may receive routed audio must be silent BEFORE the
        // first feeder adds into it. Also reset index-keyed per-track runtime
        // state whenever a different track identity moves into slot `t`
        // (track insert/delete/reorder during playback) so old pending note-offs,
        // filter memory, or launcher slots cannot leak onto a different track.
        for (int t = 0; t < trackCount; ++t)
        {
            trackBuffers[(size_t) t].clear (0, numSamples);
            sidechainBuffers[(size_t) t].clear (0, numSamples);

            const auto identity = state->tracks[(size_t) t].timingIdentity;
            if (identity != 0)
            {
                const auto prevIdentity = audioTrackIdentities[(size_t) t];
                if (prevIdentity != 0 && prevIdentity != identity)
                {
                    synths[(size_t) t].reset();
                    for (auto& o : pendingOffs[(size_t) t])
                        o.note = -1;
                    instrumentHeld[(size_t) t].clear();
                    audioFxHeld[(size_t) t].clear();
                    externalMidiHeld[(size_t) t].clear();
                    externalMidiPortSeen[(size_t) t] = -1;
                    externalMidiChannelSeen[(size_t) t] = 0;
                    instrumentChainSignature[(size_t) t] = 0;
                    for (auto& f : inputHp[(size_t) t])
                        f.reset();
                    inputHpHz[(size_t) t] = 0.0f;
                    modFollowerStates[(size_t) t].fill (0.0f);
                    sessionOwnedPrev[(size_t) t] = false;
                    lPlaying[(size_t) t] = kLNone;
                    lQueued[(size_t) t] = kLNone;
                    lPlayingA[(size_t) t].store (kLNone);
                    lQueuedA[(size_t) t].store (kLNone);
                    lPosA[(size_t) t].store (0.0f);
                }
                audioTrackIdentities[(size_t) t] = identity;
            }
        }
        for (int t = trackCount; t < maxTracks; ++t)
            audioTrackIdentities[(size_t) t] = 0;

        lastParallelNodeCount.store (0, std::memory_order_relaxed);

        // Acquire the launcher snapshot once on the single audio callback
        // thread before parallel track rendering: RealtimeStateExchange is
        // strictly single-consumer and must never be called from render workers.
        const auto* launcherState = launcherExchange.acquire();

        // One node owns only its track-indexed state. Shared fan-in (sends,
        // auxiliaries, PFL and the master sum) is reduced deterministically after
        // the whole dependency level has completed.
        auto renderTrackNode = [&] (int t, TrackRenderScratch& scratch)
        {
            if (t < 0 || t >= trackCount)
                return;

            auto& nodeMidi = scratch.midi;
            auto& nodePluginBus = scratch.pluginBus;
            nodeMidi.clear();
            pluginAuxBuffers[(size_t) t].clear (0, numSamples);
            externalMidiOutScratch[(size_t) t].clear();
            externalMidiReleaseScratch[(size_t) t].clear();
            externalMidiReleasePort[(size_t) t] = -1;
            externalMidiReleaseChannel[(size_t) t] = 0;
            hardwareSendActive[(size_t) t] = false;

            const auto& track = state->tracks[(size_t) t];
            auto& buf = trackBuffers[(size_t) t];
            const bool offlineProbeOwns =
                offlineProbeTrack.load (std::memory_order_acquire) == t;

            // Inspect the plugin chain up front:
            //  - `hasInstrumentSlot` includes bypassed instrument slots so a
            //    bypassed hosted instrument stays silent instead of falling back
            //    to the built-in SimpleSynth.
            //  - `activeInstrumentSlot` is the non-bypassed instrument (in-process
            //    or sandboxed).
            //  - `hasMidiAudioFx` covers MIDI-accepting audio inserts (vocoder,
            //    resonator, etc.) on both MIDI and audio tracks.
            bool hasInstrumentSlot = false;
            const PluginSlot* activeInstrumentSlot = nullptr;
            bool hasMidiAudioFx = false;
            bool hasMidiFx = false;
            for (const auto& slot : track.plugins)
            {
                if (! slot.isValid())
                    continue;
                if (slot.stage == PluginStage::midifx && ! slot.bypassed)
                    hasMidiFx = true;
                else if (slot.stage == PluginStage::instrument)
                {
                    hasInstrumentSlot = true;
                    if (! slot.bypassed && activeInstrumentSlot == nullptr)
                        activeInstrumentSlot = &slot;
                }
                else if (slot.stage == PluginStage::audiofx && ! slot.bypassed
                         && slot.acceptsMidi())
                {
                    hasMidiAudioFx = true;
                }
            }
            juce::AudioProcessor* instrument = activeInstrumentSlot != nullptr
                                             ? activeInstrumentSlot->instance.get() : nullptr;
            const bool hasExternalMidiOut = track.isMidi && ! offline && track.externalMidiPort >= 0;
            const bool useBuiltinSynth = track.isMidi && ! hasInstrumentSlot && ! hasExternalMidiOut;
            const bool hasPluginMidiConsumer = activeInstrumentSlot != nullptr
                                            || hasMidiAudioFx || hasExternalMidiOut;

            appendMpeSetup (t, instrument, nodeMidi);

            // 1a) The clip launcher's voice for this track runs BEFORE computing
            //     `sessionOwns` and BEFORE rendering arrangement clips/notes.
            //     That way, a clip launching on sample 0 of this block immediately
            //     silences held arrangement notes at `fireAt`, emits its own beat-1
            //     audio/MIDI cleanly, and owns the track on this block without its
            //     beat-1 note being killed on the following block. Offline renders
            //     always render the arrangement cleanly without live launcher state.
            juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, 0, numSamples);
            if (isPlaying && ! offline && ! offlineProbeOwns)
                renderLauncherTrack (t, launcherState, state, view, numSamples,
                                     playheadSamples, useBuiltinSynth,
                                     hasPluginMidiConsumer, nodeMidi);

            const bool sessionOwns = isPlaying && ! offline && (lPlaying[(size_t) t] != kLNone);
            sessionOwnedPrev[(size_t) t] = sessionOwns;

            // 1b) This track's own arrangement audio (buses/returns have none —
            //     their input was already summed in by upstream tracks).
            if (isPlaying && ! sessionOwns && ! offlineProbeOwns)
                for (const auto& clip : track.clips)
                    renderClip (clip, view, blockStartSec);

            if (track.isMidi)
            {
                // Exact end timestamp matching the next block's `blockStartSec`
                // bit-for-bit, preventing IEEE-754 boundary drops or double hits.
                const double blockEndSec = (double) (playheadSamples + numSamples) / sampleRate;
                auto it = std::lower_bound (track.notes.begin(), track.notes.end(),
                                            blockStartSec,
                                            [] (const NoteEvent& n, double tSec)
                                            { return n.startSeconds < tSec; });

                // Note chase: the notes that began before this start point and
                // are still held at it, each with the length it has left. Only
                // where playback or a render starts; the scan stops at the
                // first note of this block (`it` moves on as notes are played).
                const auto firstNoteInBlock = it;
                const bool chaseTimelineNotes = chaseHeldNotes && ! sessionOwns
                                             && ! offlineProbeOwns;
                auto forEachHeldNote = [&] (auto&& start)
                {
                    if (! chaseTimelineNotes)
                        return;
                    for (auto held = track.notes.begin(); held != firstNoteInBlock; ++held)
                    {
                        const auto remaining = (juce::int64) ((held->startSeconds
                            + held->lengthSeconds - blockStartSec) * sampleRate);
                        if (remaining > 0)
                            start (*held, remaining);
                    }
                };

                if (useBuiltinSynth)
                {
                    synths[(size_t) t].setBendRange (track.mpeConfig != 0
                        ? track.mpePitchRange : 2);
                    // No plugin instrument: the built-in synth plays the notes
                    // directly (length-based). Skip TIMELINE notes when the
                    // session clip owns the track (launcher notes were already
                    // queued into this synth by renderLauncherTrack); still
                    // render so those session notes sound.
                    if (isPlaying && ! sessionOwns && ! offlineProbeOwns)
                        for (auto sit = it; sit != track.notes.end() && sit->startSeconds < blockEndSec; ++sit)
                        {
                            const int at = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                (int) ((sit->startSeconds - blockStartSec) * sampleRate));
                            synths[(size_t) t].noteOn (sit->note, sit->velocity,
                                (juce::int64) (sit->lengthSeconds * sampleRate),
                                at, sit->channel);
                        }
                    forEachHeldNote ([&] (const NoteEvent& n, juce::int64 remaining)
                    {
                        synths[(size_t) t].noteOn (n.note, n.velocity, remaining, 0, n.channel);
                    });

                    // Feed this block's controllers to the built-in synth (block-
                    // granular; the synth smooths bend / vibrato / gain internally).
                    if (isPlaying && ! sessionOwns && ! offlineProbeOwns)
                    {
                        auto cit = std::lower_bound (track.ccEvents.begin(), track.ccEvents.end(),
                            blockStartSec, [] (const CcEvent& e, double s) { return e.timeSeconds < s; });
                        for (; cit != track.ccEvents.end() && cit->timeSeconds < blockEndSec; ++cit)
                            synths[(size_t) t].handleController (cit->msg);
                    }

                    synths[(size_t) t].render (view, numSamples);
                }

                if (hasPluginMidiConsumer)
                {
                    // Plugin instrument or MIDI-accepting audio insert: emit ons
                    // now, park the offs (they may land many blocks later) into
                    // nodeMidi for the chain.
                    auto& offs = pendingOffs[(size_t) t];

                    // Controller/expression messages are inserted before note
                    // ons, so an MPE note begins with the correct bend/pressure
                    // even when both events share sample zero.
                    if (isPlaying && ! sessionOwns && ! offlineProbeOwns)
                    {
                        auto cit = std::lower_bound (track.ccEvents.begin(), track.ccEvents.end(),
                            blockStartSec, [] (const CcEvent& e, double s) { return e.timeSeconds < s; });
                        for (; cit != track.ccEvents.end() && cit->timeSeconds < blockEndSec; ++cit)
                        {
                            const int at = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                (int) ((cit->timeSeconds - blockStartSec) * sampleRate));
                            nodeMidi.addEvent (cit->msg, at);
                        }
                    }

                    // Chased notes start on the block's first sample, after the
                    // controllers above, and end where they would have.
                    forEachHeldNote ([&] (const NoteEvent& n, juce::int64 remaining)
                    {
                        releasePendingNoteIfActive (t, n.note, n.channel, 0, nodeMidi);
                        nodeMidi.addEvent (
                            juce::MidiMessage::noteOn (n.channel, n.note, n.velocity), 0);
                        schedulePendingOff (t, n.note, n.channel, remaining, 0, nodeMidi);
                    });

                    // Timeline note-ons are muted while the session clip owns the
                    // track (the launcher's notes already went into nodeMidi).
                    // Any active pending note-off on the same pitch/channel is
                    // flushed BEFORE the new note-on so back-to-back legato and
                    // overlapping notes emit [NoteOff, NoteOn] and never let the
                    // earlier note's off cancel the new note.
                    if (isPlaying && ! sessionOwns && ! offlineProbeOwns)
                        for (; it != track.notes.end() && it->startSeconds < blockEndSec; ++it)
                        {
                            const int at = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                (int) ((it->startSeconds - blockStartSec) * sampleRate));
                            releasePendingNoteIfActive (t, it->note, it->channel, at, nodeMidi);
                            nodeMidi.addEvent (
                                juce::MidiMessage::noteOn (it->channel, it->note, it->velocity), at);
                            schedulePendingOff (t, it->note, it->channel,
                                at + (juce::int64) (it->lengthSeconds * sampleRate), at,
                                nodeMidi);
                        }

                    for (auto& o : offs)
                    {
                        if (o.note < 0) continue;
                        if (o.samplesLeft < numSamples)
                        {
                            nodeMidi.addEvent (juce::MidiMessage::noteOff (o.channel, o.note),
                                               juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                                             (int) o.samplesLeft));
                            o.note = -1;
                        }
                        else
                        {
                            o.samplesLeft -= numSamples;
                        }
                    }

                    // The probe enters at the same point as timeline MIDI so
                    // every MIDI effect and the full instrument channel still
                    // participates. Absolute sample bounds keep both edges
                    // exact when they land in the middle of a render block.
                    if (isPlaying && offlineProbeOwns)
                    {
                        const auto blockFirst = playheadSamples;
                        const auto blockPastLast = blockFirst + numSamples;
                        const auto on = offlineProbeOnSample.load (std::memory_order_relaxed);
                        const auto off = offlineProbeOffSample.load (std::memory_order_relaxed);
                        const int note = offlineProbeNote.load (std::memory_order_relaxed);
                        if (on >= blockFirst && on < blockPastLast)
                            nodeMidi.addEvent (juce::MidiMessage::noteOn (
                                1, note, (juce::uint8) offlineProbeVelocity.load (
                                    std::memory_order_relaxed)),
                                (int) (on - blockFirst));
                        if (off >= blockFirst && off < blockPastLast)
                            nodeMidi.addEvent (juce::MidiMessage::noteOff (1, note),
                                               (int) (off - blockFirst));
                    }
                }
                else
                {
                    // Instrument is bypassed (and no MIDI-accepting audiofx):
                    // drop any parked note-offs so un-bypassing later does not
                    // fire stale events.
                    for (auto& o : pendingOffs[(size_t) t])
                        o.note = -1;
                }
            }

            // Live playing lands on the routed track for both MIDI tracks with
            // an active instrument/MIDI-audiofx AND audio tracks hosting a
            // MIDI-accepting audio effect (such as a vocoder or resonator).
            if (hasPluginMidiConsumer)
            {
                for (int i = 0; i < liveBatchCount; ++i)
                    if (liveBatchRoute[(size_t) i] == t)
                        nodeMidi.addEvent (liveBatch[(size_t) i].message(), 0);
            }

            // Normal software monitoring enters at the actual track input, so
            // trim, polarity, HPF, inserts, fader, sends and routing all behave
            // exactly as they do for a clip. Low-latency mode takes the direct
            // path later and never reaches this graph.
            if (fullInputMonitoring && t < maxTracks)
                for (int ch = 0; ch < 2; ++ch)
                    buf.addFrom (ch, 0, monitorTrackBuffers[(size_t) t], ch,
                                 0, numSamples);

            // Resolve every transport/static modulation source once before the
            // plugin chain (so LFO/envelope/step/macro can modulate MIDI-FX and
            // instrument parameters too). Envelope followers depend on the
            // track's input audio, so they run inside `applyTrackInputStage`
            // — before inserts on audio/built-in-synth tracks, and immediately
            // after the instrument plugin on hosted-instrument tracks.
            std::array<float, maxTrackModulators> modValues {};
            const int modCount = juce::jmin ((int) track.modulators.size(), maxTrackModulators);

            for (int modIndex = 0; modIndex < modCount; ++modIndex)
            {
                const auto& mod = track.modulators[(size_t) modIndex];
                if (mod.source == dsp::TrackModSource::follower)
                    continue;
                const double cycles = mod.sync
                    ? blockQuarter / juce::jmax (1.0e-6, mod.rateBeats)
                    : blockStartSec * mod.rateHz;
                switch (mod.source)
                {
                    case dsp::TrackModSource::lfo:
                        modValues[(size_t) modIndex] = dsp::lfoValue (
                            mod.shape, cycles + mod.phase, mod.bipolar);
                        break;
                    case dsp::TrackModSource::envelope:
                    {
                        const float periodMs = (float) (mod.sync
                            ? mod.rateBeats * 60000.0 / juce::jmax (1.0, state->tempoMap.bpmAtQuarter (blockQuarter))
                            : 1000.0 / juce::jmax (0.001, mod.rateHz));
                        modValues[(size_t) modIndex] = dsp::repeatingEnvelopeValue (
                            cycles + mod.phase, mod.attackMs / periodMs,
                            mod.releaseMs / periodMs, mod.bipolar);
                        break;
                    }
                    case dsp::TrackModSource::follower:
                        break;
                    case dsp::TrackModSource::step:
                    {
                        const double elapsedSteps = mod.sync
                            ? blockQuarter / juce::jmax (1.0e-6, mod.rateBeats)
                            : blockStartSec * mod.rateHz;
                        modValues[(size_t) modIndex] = dsp::stepModulatorValue (
                            elapsedSteps + mod.phase * 8.0, mod.stepValues, mod.bipolar);
                        break;
                    }
                    case dsp::TrackModSource::macro:
                        modValues[(size_t) modIndex] = dsp::macroModulatorValue (
                            mod.macroValue, mod.bipolar);
                        break;
                }
            }

            // Input stage: trim + polarity + input HPF + follower modulators.
            // Applied before inserts on audio / SimpleSynth tracks, and right
            // after the hosted instrument on instrument tracks so it shapes the
            // actual audio produced by the instrument before downstream inserts.
            bool inputStageApplied = false;
            auto applyTrackInputStage = [&] ()
            {
                if (inputStageApplied)
                    return;
                inputStageApplied = true;

                if (track.invertPol || std::abs (track.trimDb) > 1.0e-6f)
                {
                    const float g = juce::Decibels::decibelsToGain (track.trimDb)
                                        * (track.invertPol ? -1.0f : 1.0f);
                    for (int ch = 0; ch < view.getNumChannels(); ++ch)
                        juce::FloatVectorOperations::multiply (view.getWritePointer (ch), g, numSamples);
                }

                if (track.hpHz > 0.0f && t < maxTracks)
                {
                    if (std::abs (inputHpHz[(size_t) t] - track.hpHz) > 1.0e-4f)
                    {
                        inputHpHz[(size_t) t] = track.hpHz;
                        for (auto& f : inputHp[(size_t) t])
                        {
                            f.makeHighpass (sampleRate, track.hpHz, 0.707f);
                            f.reset();   // a cutoff change must not ring out the old state
                        }
                    }

                    const int chans = juce::jmin (view.getNumChannels(), 2);
                    for (int ch = 0; ch < chans; ++ch)
                    {
                        auto* d = view.getWritePointer (ch);
                        auto& f = inputHp[(size_t) t][(size_t) ch];
                        for (int i = 0; i < numSamples; ++i)
                            d[i] = f.process (d[i]);
                    }
                }
                else if (t < maxTracks && inputHpHz[(size_t) t] != 0.0f)
                {
                    // Switched off: forget the cutoff so re-enabling starts clean
                    // rather than resuming a filter mid-ring.
                    inputHpHz[(size_t) t] = 0.0f;
                    for (auto& f : inputHp[(size_t) t]) f.reset();
                }

                float inputLevel = 0.0f;
                for (int ch = 0; ch < view.getNumChannels(); ++ch)
                    inputLevel = juce::jmax (inputLevel, view.getMagnitude (ch, 0, numSamples));

                for (int modIndex = 0; modIndex < modCount; ++modIndex)
                {
                    const auto& mod = track.modulators[(size_t) modIndex];
                    if (mod.source != dsp::TrackModSource::follower)
                        continue;
                    const float detector = juce::jlimit (0.0f, 1.0f,
                        inputLevel * juce::Decibels::decibelsToGain (mod.sensitivityDb));
                    auto& stateValue = modFollowerStates[(size_t) t][(size_t) modIndex];
                    stateValue = dsp::followEnvelopeBlock (stateValue, detector, sampleRate,
                        numSamples, mod.attackMs, mod.releaseMs);
                    modValues[(size_t) modIndex] = mod.bipolar
                        ? stateValue * 2.0f - 1.0f : stateValue;
                }
            };

            if (! hasInstrumentSlot)
                applyTrackInputStage();

            // Insert chain: param automation, then each plugin in staged order
            // (snapshot is ordered midifx → instrument → audiofx). MIDI-FX
            // transform nodeMidi in place; the instrument and any explicitly
            // MIDI-aware audio insert consume that same transformed stream.
            // Ordinary audio effects still get an empty MIDI buffer.
            std::uintptr_t chainSignature = 0;
            for (const auto& slot : track.plugins)
                if ((slot.stage == PluginStage::midifx || slot.stage == PluginStage::instrument)
                    && ! slot.bypassed && slot.isValid())
                    chainSignature = chainSignature * (std::uintptr_t) 1000003u
                        + (slot.renderProxy != nullptr
                               ? reinterpret_cast<std::uintptr_t> (slot.renderProxy.get())
                               : reinterpret_cast<std::uintptr_t> (slot.instance.get()));
            const bool instrumentChainChanged = chainSignature != instrumentChainSignature[(size_t) t];
            instrumentChainSignature[(size_t) t] = chainSignature;
            auto& heldByInstrument = instrumentHeld[(size_t) t];
            auto& heldByAudioFx    = audioFxHeld[(size_t) t];

            // Prepend transport stop/panic/jump flush messages to MIDI-FX once
            // before they run, so stateful arpeggiators/chord-holders reset in
            // the same single processBlock call as this block's new events.
            if (hasMidiFx && (flushPluginsOnCut || releaseHeldOnJump))
            {
                auto& flush = scratch.release;
                flush.clear();
                for (int ch = 1; ch <= 16; ++ch)
                {
                    flush.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                    flush.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
                    if (cutSound)
                        flush.addEvent (juce::MidiMessage::allSoundOff (ch), 0);
                }
                flush.addEvents (nodeMidi, 0, -1, 0);
                nodeMidi.swapWith (flush);
            }

            auto buildConsumerMidi = [&] (HeldNoteTracker& held, bool extraRelease) -> juce::MidiBuffer&
            {
                auto& out = scratch.plugin;
                out.clear();
                const bool doFlush = flushPluginsOnCut || releaseHeldOnJump
                                  || (extraRelease && held.any());
                if (doFlush)
                {
                    held.releaseAll (out, 0);
                    if (flushPluginsOnCut)
                    {
                        for (int ch = 1; ch <= 16; ++ch)
                        {
                            out.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                            out.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
                            if (cutSound)
                                out.addEvent (juce::MidiMessage::allSoundOff (ch), 0);
                        }
                    }
                    else if (releaseHeldOnJump)
                    {
                        for (int ch = 1; ch <= 16; ++ch)
                            out.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                    }
                }
                out.addEvents (nodeMidi, 0, -1, 0);
                held.observe (out);
                return out;
            };

            for (int slotIndex = 0; slotIndex < (int) track.plugins.size(); ++slotIndex)
            {
                const auto& slot = track.plugins[(size_t) slotIndex];
                if (slot.stage == PluginStage::audiofx && ! inputStageApplied)
                    applyTrackInputStage();

                if (slot.bypassed || ! slot.isValid())
                {
                    // A bypassed instrument (or MIDI-accepting audio insert)
                    // hears no MIDI, so notes it held at the moment of bypass
                    // would never get their note-offs and would ring again when
                    // switched back on. Release them once, into a discarded buffer.
                    if (slot.bypassed && slot.isValid())
                    {
                        HeldNoteTracker* bypassedHeld = nullptr;
                        if (slot.stage == PluginStage::instrument && heldByInstrument.any())
                            bypassedHeld = &heldByInstrument;
                        else if (slot.stage == PluginStage::audiofx && slot.acceptsMidi()
                                 && heldByAudioFx.any())
                            bypassedHeld = &heldByAudioFx;

                        if (bypassedHeld != nullptr)
                        {
                            auto& release = scratch.release;
                            release.clear();
                            bypassedHeld->releaseAll (release, 0);
                            const int channels = juce::jlimit (2, maxPluginBusChannels,
                                                               slot.pluginBufferChannels);
                            juce::AudioBuffer<float> sink (scratch.pluginBus.getArrayOfWritePointers(),
                                                           channels, numSamples);
                            sink.clear();
                            slot.processBlock (sink, release, enginePlayHead.info, offline, offlineSerial);
                            sink.clear();
                        }
                    }
                    if (slot.stage == PluginStage::instrument && ! inputStageApplied)
                        applyTrackInputStage();
                    continue;
                }

                const int parameterCount = slot.getParameterCount();

                for (const auto& pa : slot.paramAutos)
                {
                    if (pa.paramIndex >= 0 && pa.paramIndex < parameterCount)
                    {
                        const float base = pa.points.empty()
                            ? pa.baseValue
                            : automation::evaluate (pa.points, blockStartSec);
                        const float trim = pa.trimPoints.empty()
                            ? 0.0f
                            : automation::evaluate (pa.trimPoints, blockStartSec);
                        slot.setParameterValue (
                            pa.paramIndex, juce::jlimit (0.0f, 1.0f, base + trim));
                    }
                }

                // Modulation on plugin params: visit each routed parameter once,
                // sum every source that reaches it, then apply that sum to the
                // automated/static base. No source can overwrite another and
                // no drift accumulates from reading back last block's value.
                for (int modIndex = 0; modIndex < modCount; ++modIndex)
                {
                    const auto& mod = track.modulators[(size_t) modIndex];
                    for (int routeIndex = 0; routeIndex < (int) mod.routes.size(); ++routeIndex)
                    {
                        const auto& r = mod.routes[(size_t) routeIndex];
                        if (r.dest != ModRoute::Dest::pluginParam || r.pluginIndex != slotIndex)
                            continue;
                        if (r.paramIndex < 0 || r.paramIndex >= parameterCount)
                            continue;

                        bool alreadyVisited = false;
                        for (int earlierMod = 0; earlierMod <= modIndex && ! alreadyVisited; ++earlierMod)
                        {
                            const auto& earlierRoutes = track.modulators[(size_t) earlierMod].routes;
                            const int end = earlierMod == modIndex ? routeIndex : (int) earlierRoutes.size();
                            for (int earlierRoute = 0; earlierRoute < end; ++earlierRoute)
                            {
                                const auto& candidate = earlierRoutes[(size_t) earlierRoute];
                                if (candidate.dest == ModRoute::Dest::pluginParam
                                    && candidate.pluginIndex == slotIndex
                                    && candidate.paramIndex == r.paramIndex)
                                {
                                    alreadyVisited = true;
                                    break;
                                }
                            }
                        }
                        if (alreadyVisited)
                            continue;

                        float base = r.baseValue;
                        for (const auto& pa : slot.paramAutos)
                            if (pa.paramIndex == r.paramIndex)
                            {
                                base = pa.points.empty()
                                    ? pa.baseValue
                                    : automation::evaluate (pa.points, blockStartSec);
                                if (! pa.trimPoints.empty())
                                    base += automation::evaluate (pa.trimPoints, blockStartSec);
                                break;
                            }

                        float modulationSum = 0.0f;
                        for (int sourceIndex = 0; sourceIndex < modCount; ++sourceIndex)
                            for (const auto& contribution : track.modulators[(size_t) sourceIndex].routes)
                                if (contribution.dest == ModRoute::Dest::pluginParam
                                    && contribution.pluginIndex == slotIndex
                                    && contribution.paramIndex == r.paramIndex)
                                {
                                    const float value = dsp::applyModResponseCurve (
                                        modValues[(size_t) sourceIndex], contribution.curve);
                                    modulationSum += value * contribution.depth;
                                }
                        slot.setParameterValue (
                            r.paramIndex, juce::jlimit (0.0f, 1.0f,
                                                       base + modulationSum));
                    }
                }

                auto captureAuxOutputs = [&] (const juce::AudioBuffer<float>& processed)
                {
                    auto& aux = pluginAuxBuffers[(size_t) t];
                    for (const auto& route : slot.outputRoutes)
                    {
                        const int storage = route.storageChannel();
                        for (int channel = 0; channel < route.numChannels; ++channel)
                            if (storage + channel < aux.getNumChannels()
                                && route.firstChannel + channel < processed.getNumChannels())
                                aux.copyFrom (storage + channel, 0, processed,
                                              route.firstChannel + channel, 0, numSamples);
                    }
                };
                auto processSlot = [&] (juce::AudioBuffer<float>& pluginAudio,
                                        juce::MidiBuffer& pluginMidi)
                {
                    const bool ok = slot.processBlock (pluginAudio, pluginMidi,
                                                       enginePlayHead.info,
                                                       offline, offlineSerial);
                    if (! ok && offline)
                        offlinePluginFailure.store (true, std::memory_order_release);
                };

                switch (slot.stage)
                {
                    case PluginStage::midifx:
                        processSlot (view, nodeMidi); // transform, keep
                        break;

                    case PluginStage::instrument:
                    {
                        // Keep the post-MIDI-FX note stream available to any
                        // later audio insert that explicitly consumes MIDI
                        // (for example the vocoder's internal carrier). Plain
                        // audio effects still receive an empty buffer below.
                        auto& instrumentMidi = buildConsumerMidi (
                            heldByInstrument, instrumentChainChanged);
                        if (! slot.outputRoutes.empty() && slot.pluginBufferChannels > 2)
                        {
                            const int channels = juce::jlimit (
                                2, maxPluginBusChannels, slot.pluginBufferChannels);
                            nodePluginBus.clear (0, numSamples);
                            for (int ch = 0; ch < 2; ++ch)
                                nodePluginBus.copyFrom (ch, 0, buf, ch, 0, numSamples);

                            juce::AudioBuffer<float> pluginView (
                                nodePluginBus.getArrayOfWritePointers(), channels, numSamples);
                            processSlot (pluginView, instrumentMidi);
                            for (int ch = 0; ch < 2; ++ch)
                                buf.copyFrom (ch, 0, nodePluginBus, ch, 0, numSamples);

                            // Keep routed auxiliary buses private to this node
                            // until the level's deterministic fan-in reduction.
                            captureAuxOutputs (nodePluginBus);
                        }
                        else
                        {
                            processSlot (view, instrumentMidi);
                        }
                        applyTrackInputStage();
                        break;
                    }

                    case PluginStage::audiofx:
                    default:
                    {
                        juce::MidiBuffer noMidi;
                        auto& effectMidi = slot.acceptsMidi()
                            ? buildConsumerMidi (heldByAudioFx, false) : noMidi;
                        const bool routedKey = slot.sidechainSourceIndex >= 0
                            && slot.sidechainSourceIndex < trackCount
                            && slot.sidechainChannels > 0;
                        const bool routedOutputs = ! slot.outputRoutes.empty()
                            && slot.pluginBufferChannels > 2;
                        if (routedKey || routedOutputs)
                        {
                            // A routed plugin sees one process buffer laid out
                            // exactly as JUCE specifies: main input/output first,
                            // then enabled auxiliary buses. Input and output bus
                            // offsets may overlap, as required by JUCE. Scratch
                            // storage is allocated in prepare(), never here.
                            const int channels = juce::jlimit (
                                2, maxPluginBusChannels, slot.pluginBufferChannels);
                            nodePluginBus.clear (0, numSamples);
                            for (int ch = 0; ch < 2; ++ch)
                                nodePluginBus.copyFrom (ch, 0, buf, ch, 0, numSamples);

                            if (routedKey)
                            {
                                // Read the pre-PDC post-fader key buffer so the
                                // detector aligns with this track's pre-PDC audio.
                                const auto& key =
                                    sidechainBuffers[(size_t) slot.sidechainSourceIndex];
                                if (slot.sidechainChannels == 1)
                                {
                                    nodePluginBus.copyFrom (2, 0, key.getReadPointer (0),
                                                               numSamples, 0.5f);
                                    nodePluginBus.addFrom  (2, 0, key, 1, 0,
                                                               numSamples, 0.5f);
                                }
                                else
                                {
                                    nodePluginBus.copyFrom (2, 0, key, 0, 0, numSamples);
                                    nodePluginBus.copyFrom (3, 0, key, 1, 0, numSamples);
                                }
                            }

                            juce::AudioBuffer<float> pluginView (
                                nodePluginBus.getArrayOfWritePointers(), channels, numSamples);
                            processSlot (pluginView, effectMidi);
                            for (int ch = 0; ch < 2; ++ch)
                                buf.copyFrom (ch, 0, nodePluginBus, ch, 0, numSamples);
                            if (routedOutputs)
                                captureAuxOutputs (nodePluginBus);
                        }
                        else
                        {
                            processSlot (view, effectMidi);
                        }
                        break;
                    }
                }
            }

            if (! inputStageApplied)
                applyTrackInputStage();

            // External hardware MIDI output: mirror the post-MIDI-FX stream
            // (with held-note tracking and stop/seek/panic/port-change flush)
            // into this track's private scratch; reduceTrackOutputs pushes it
            // serially into ExternalMidiSink on the main audio thread.
            if (! offline && track.isMidi)
            {
                auto& heldExt = externalMidiHeld[(size_t) t];
                const int prevPort = externalMidiPortSeen[(size_t) t];
                const int prevChan = externalMidiChannelSeen[(size_t) t];
                const bool portChanged = prevPort != track.externalMidiPort
                                      || prevChan != track.externalMidiChannel;
                if (portChanged && prevPort >= 0 && heldExt.any())
                {
                    externalMidiReleasePort[(size_t) t] = prevPort;
                    externalMidiReleaseChannel[(size_t) t] = prevChan;
                    heldExt.releaseAll (externalMidiReleaseScratch[(size_t) t], 0);
                }
                externalMidiPortSeen[(size_t) t] = track.externalMidiPort;
                externalMidiChannelSeen[(size_t) t] = track.externalMidiChannel;

                if (hasExternalMidiOut)
                {
                    auto& extOut = externalMidiOutScratch[(size_t) t];
                    const bool doFlush = flushPluginsOnCut || releaseHeldOnJump;
                    if (doFlush)
                    {
                        heldExt.releaseAll (extOut, 0);
                        const bool singleCh = track.externalMidiChannel >= 1
                                           && track.externalMidiChannel <= 16;
                        const int firstCh = singleCh ? track.externalMidiChannel : 1;
                        const int lastCh  = singleCh ? track.externalMidiChannel : 16;
                        if (flushPluginsOnCut)
                        {
                            for (int ch = firstCh; ch <= lastCh; ++ch)
                            {
                                extOut.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                                extOut.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
                                if (cutSound)
                                    extOut.addEvent (juce::MidiMessage::allSoundOff (ch), 0);
                            }
                        }
                        else if (releaseHeldOnJump)
                        {
                            for (int ch = firstCh; ch <= lastCh; ++ch)
                                extOut.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                        }
                    }
                    extOut.addEvents (nodeMidi, 0, -1, 0);
                    heldExt.observe (extOut);
                }
                else
                {
                    heldExt.clear();
                }
            }

            // Hardware audio insert: send post-insert signal to physical output
            // channel(s) and blend the hardware return captured at callback
            // entry back into the channel strip. Bypassed during offline render.
            if (! offline && track.hwInsert.enabled
                && track.hwInsert.outChannel >= 0 && track.hwInsert.inChannel >= 0)
            {
                auto& sendBuf = hardwareSendScratch[(size_t) t];
                const int copySamples = juce::jmin (numSamples, sendBuf.getNumSamples());
                const float sendG = track.hwInsert.sendGain;
                const float retG  = track.hwInsert.returnGain;
                const float mix   = juce::jlimit (0.0f, 1.0f, track.hwInsert.mix);
                const float dry   = 1.0f - mix;
                const float wet   = mix * retG;
                const int width   = track.hwInsert.numChannels == 1 ? 1 : 2;
                const auto* srcL  = buf.getReadPointer (0);
                const auto* srcR  = buf.getReadPointer (1);
                auto* dstSendL    = sendBuf.getWritePointer (0);
                auto* dstSendR    = sendBuf.getWritePointer (1);

                if (width == 1)
                {
                    for (int i = 0; i < copySamples; ++i)
                        dstSendL[i] = 0.5f * (srcL[i] + srcR[i]) * sendG;
                    juce::FloatVectorOperations::clear (dstSendR, copySamples);
                }
                else
                {
                    for (int i = 0; i < copySamples; ++i)
                    {
                        dstSendL[i] = srcL[i] * sendG;
                        dstSendR[i] = srcR[i] * sendG;
                    }
                }
                hardwareSendActive[(size_t) t] = true;

                auto* outL = buf.getWritePointer (0);
                auto* outR = buf.getWritePointer (1);
                const int inCh = track.hwInsert.inChannel;
                const int availSamples = juce::jmin (numSamples,
                                                     hardwareInputScratch.getNumSamples());
                const bool hasInL = inCh < hardwareInputCapturedChannels
                                 && inCh < hardwareInputScratch.getNumChannels();
                const bool hasInR = width == 2
                                 && (inCh + 1) < hardwareInputCapturedChannels
                                 && (inCh + 1) < hardwareInputScratch.getNumChannels();
                const float* retL = hasInL ? hardwareInputScratch.getReadPointer (inCh) : nullptr;
                const float* retR = hasInR ? hardwareInputScratch.getReadPointer (inCh + 1) : retL;

                for (int i = 0; i < availSamples; ++i)
                {
                    const float rL = retL != nullptr ? retL[i] : 0.0f;
                    const float rR = retR != nullptr ? retR[i] : 0.0f;
                    outL[i] = outL[i] * dry + rL * wet;
                    outR[i] = outR[i] * dry + rR * wet;
                }
            }

            // Preserve the pre-fader tap before processing the node in place.
            // A delayed track needs this copy even without sends: the same delay
            // is applied to the pre-fader path so PFL and future sends remain in
            // time. Freeze keeps a separate raw copy and deliberately excludes
            // both PDC and the user's track-delay setting.
            const bool wantsRawPreFaderTap =
                exportTrackTapPreFader.load (std::memory_order_relaxed)
                && exportTrackTap.load (std::memory_order_relaxed) == t;
            bool needsPreFaderCopy = track.pfl;
            for (const auto& send : track.sends)
                needsPreFaderCopy = needsPreFaderCopy || send.preFader;
            needsPreFaderCopy = needsPreFaderCopy || track.pdcDelaySamples > 0
                                                   || wantsRawPreFaderTap;
            if (needsPreFaderCopy)
                for (int ch = 0; ch < 2; ++ch)
                    preFaderBuffers[(size_t) t].copyFrom (ch, 0, buf, ch, 0, numSamples);
            if (wantsRawPreFaderTap)
                for (int ch = 0; ch < 2; ++ch)
                    exportPreFaderBuffers[(size_t) t].copyFrom (
                        ch, 0, preFaderBuffers[(size_t) t], ch, 0, numSamples);

            // 3) Gain + pan in place. Automation (evaluated at block start)
            //    overrides the static value; LFO modulation then ADDS on top.
            //    The smoother still ramps, so fader moves, breakpoint jumps and
            //    LFO steps all stay click-free.
            float gainModDb = 0.0f, panMod = 0.0f;
            for (int modIndex = 0; modIndex < modCount; ++modIndex)
            {
                const auto& mod = track.modulators[(size_t) modIndex];
                for (const auto& r : mod.routes)
                {
                    const float v = dsp::applyModResponseCurve (
                        modValues[(size_t) modIndex], r.curve);
                    if (r.dest == ModRoute::Dest::trackGain)      gainModDb += v * r.depth * gainModRangeDb;
                    else if (r.dest == ModRoute::Dest::trackPan)  panMod    += v * r.depth;
                }
            }

            const float gainTrimDb = track.gainTrimAuto.empty()
                ? 0.0f : automation::evaluate (track.gainTrimAuto, blockStartSec);
            float gDb = (track.gainAuto.empty()
                          ? track.gainDb
                          : automation::evaluate (track.gainAuto, blockStartSec))
                      + gainTrimDb + gainModDb;

            // VCA: add the controlling fader's dB, evaluated the same way, so a
            // VCA's own automation moves its members. Adding in dB is what
            // makes it a VCA rather than a bus - the member keeps its own
            // routing, inserts and sends, and only its level moves. Muting the
            // VCA (static or automated) also mutes its members.
            bool vcaMutedNow = false;
            if (track.vcaIndex >= 0 && track.vcaIndex < (int) state->tracks.size())
            {
                const auto& vca = state->tracks[(size_t) track.vcaIndex];
                gDb += (vca.gainAuto.empty()
                          ? vca.gainDb
                          : automation::evaluate (vca.gainAuto, blockStartSec))
                     + (vca.gainTrimAuto.empty()
                          ? 0.0f
                          : automation::evaluate (vca.gainTrimAuto, blockStartSec));
                vcaMutedNow = ! vca.audible
                           || (! vca.muteAuto.empty()
                               && automation::evaluate (vca.muteAuto, blockStartSec) >= 0.5f);
            }
            const float panTrim = track.panTrimAuto.empty()
                ? 0.0f : automation::evaluate (track.panTrimAuto, blockStartSec);
            const float panLeftTrim = track.panLeftTrimAuto.empty()
                ? 0.0f : automation::evaluate (track.panLeftTrimAuto, blockStartSec);
            const float panRightTrim = track.panRightTrimAuto.empty()
                ? 0.0f : automation::evaluate (track.panRightTrimAuto, blockStartSec);
            const float panTarget = juce::jlimit (-1.0f, 1.0f,
                                (track.panAuto.empty()
                                ? track.pan
                                : automation::evaluate (track.panAuto, blockStartSec))
                                + panTrim + panMod);
            const float panLeftTarget = juce::jlimit (-1.0f, 1.0f,
                                (track.panLeftAuto.empty()
                                ? track.panLeft
                                : automation::evaluate (track.panLeftAuto, blockStartSec))
                                + panLeftTrim + panMod);
            const float panRightTarget = juce::jlimit (-1.0f, 1.0f,
                                (track.panRightAuto.empty()
                                ? track.panRight
                                : automation::evaluate (track.panRightAuto, blockStartSec))
                                + panRightTrim + panMod);

            // Mute automation (or a muted controlling VCA) overrides the static
            // audible flag for this block.
            const bool mutedNow = vcaMutedNow
                               || (! track.muteAuto.empty()
                                   && automation::evaluate (track.muteAuto, blockStartSec) >= 0.5f);

            trackGains[(size_t) t].setTargetValue (
                (track.audible && ! mutedNow) ? juce::Decibels::decibelsToGain (gDb) : 0.0f);
            trackPans[(size_t) t].setTargetValue (track.dualPan ? panLeftTarget : panTarget);
            if (track.dualPan)
                trackRightPans[(size_t) t].setTargetValue (panRightTarget);
            if (initialiseMixSmoothers)
            {
                trackGains[(size_t) t].setCurrentAndTargetValue (
                    trackGains[(size_t) t].getTargetValue());
                trackPans[(size_t) t].setCurrentAndTargetValue (
                    trackPans[(size_t) t].getTargetValue());
                trackRightPans[(size_t) t].setCurrentAndTargetValue (
                    trackRightPans[(size_t) t].getTargetValue());
            }

            float peak = 0.0f, sumSq = 0.0f;
            float prePeak = 0.0f, preSumSq = 0.0f;
            auto* left  = buf.getWritePointer (0);
            auto* right = buf.getWritePointer (1);

            // Read the law (and the meter tap point) once per block, not per
            // sample: neither can change mid-block, and this keeps the atomics
            // out of the inner loop.
            const auto blockPanLaw = panLawAtomic.load (std::memory_order_relaxed);
            const bool preMeters   = preFaderMetersA.load (std::memory_order_relaxed);

            for (int i = 0; i < numSamples; ++i)
            {
                const float g   = trackGains[(size_t) t].getNextValue();
                const float pan = trackPans[(size_t) t].getNextValue();
                const float panRight = track.dualPan
                    ? trackRightPans[(size_t) t].getNextValue() : 1.0f;

                if (preMeters)
                {
                    prePeak   = juce::jmax (prePeak, std::abs (left[i]), std::abs (right[i]));
                    preSumSq += left[i] * left[i] + right[i] * right[i];
                }

                // Pan law is a project setting (see dsp::panGains) — constant
                // power by default, but a mix headed for mono wants linear.
                float pl = 1.0f, pr = 1.0f;
                dsp::panGains (pan, blockPanLaw, pl, pr);

                if (track.dualPan)
                {
                    // Dual pan positions each input channel independently.
                    // Defaults (-1,+1) are exact unity stereo; crossing the
                    // controls swaps the image, and matching positions narrows
                    // or collapses it without throwing either input away.
                    float lToL = 1.0f, lToR = 0.0f, rToL = 0.0f, rToR = 1.0f;
                    dsp::panGains (pan,      blockPanLaw, lToL, lToR);
                    dsp::panGains (panRight, blockPanLaw, rToL, rToR);
                    const float l = left[i], r = right[i];
                    left[i]  = g * (l * lToL + r * rToL);
                    right[i] = g * (l * lToR + r * rToR);
                }
                else if (track.stereoPan)
                {
                    // True stereo pan: place the two INPUT channels at pan-1
                    // and pan+1 (clamped) and mix them, so panning right slides
                    // the whole image right instead of muting the left channel.
                    // Four gains, two panGains calls, no branching per channel.
                    float lToL = 1.0f, lToR = 0.0f, rToL = 0.0f, rToR = 1.0f;
                    dsp::panGains (juce::jlimit (-1.0f, 1.0f, pan - 1.0f), blockPanLaw, lToL, lToR);
                    dsp::panGains (juce::jlimit (-1.0f, 1.0f, pan + 1.0f), blockPanLaw, rToL, rToR);
                    const float l = left[i], r = right[i];
                    left[i]  = g * (l * lToL + r * rToL);
                    right[i] = g * (l * lToR + r * rToR);
                }
                else
                {
                    left[i]  *= g * pl;
                    right[i] *= g * pr;
                }

                peak   = juce::jmax (peak, std::abs (left[i]), std::abs (right[i]));
                sumSq += left[i] * left[i] + right[i] * right[i];
            }
            trackPeaks[(size_t) t].store (preMeters ? prePeak : peak);
            // Latch on full scale AT THE OUTPUT, whatever the meters display -
            // clipping is about the level actually leaving the track, and the
            // latch must not change meaning when the tap point does.
            if (peak >= 1.0f)
                trackClipped[(size_t) t].store (true, std::memory_order_relaxed);
            trackRms[(size_t) t].store (numSamples > 0
                ? std::sqrt ((preMeters ? preSumSq : sumSq) / (float) (numSamples * 2)) : 0.0f);

            // Capture the post-fader signal BEFORE PDC delay so downstream
            // sidechain detectors receive a key time-aligned with their own
            // pre-PDC input audio.
            for (int ch = 0; ch < 2; ++ch)
                sidechainBuffers[(size_t) t].copyFrom (ch, 0, buf, ch, 0, numSamples);

            // 5) Combined PDC + signed user track delay. It is applied after the
            //    complete strip, so inserts, automation and fader moves shift
            //    together. The paired pre-fader path shifts by the same amount,
            //    keeping sends and PFL coherent with the main route.
            if (track.pdcDelaySamples > 0)
                applyPdcDelay (t, buf, preFaderBuffers[(size_t) t],
                               track.pdcDelaySamples, numSamples);

            bool needsPostFaderCopy = false;
            for (const auto& send : track.sends)
                needsPostFaderCopy = needsPostFaderCopy || ! send.preFader;
            if (needsPostFaderCopy)
                for (int ch = 0; ch < 2; ++ch)
                    postFaderBuffers[(size_t) t].copyFrom (ch, 0, buf, ch, 0, numSamples);
        };

        auto reduceTrackOutputs = [&] (int t)
        {
            if (t < 0 || t >= trackCount)
                return;

            const auto& track = state->tracks[(size_t) t];
            const auto& buf = trackBuffers[(size_t) t];

            // Flush external hardware MIDI output serially on the main audio thread.
            if (! offline)
            {
                if (auto* sink = externalMidiSink.load (std::memory_order_acquire))
                {
                    const double blockNowMs = juce::Time::getMillisecondCounterHiRes();
                    const int relPort = externalMidiReleasePort[(size_t) t];
                    if (relPort >= 0 && ! externalMidiReleaseScratch[(size_t) t].isEmpty())
                    {
                        const int relChan = externalMidiReleaseChannel[(size_t) t];
                        for (const auto meta : externalMidiReleaseScratch[(size_t) t])
                            sink->pushMessage (relPort, relChan, meta.getMessage(), blockNowMs);
                        externalMidiReleaseScratch[(size_t) t].clear();
                        externalMidiReleasePort[(size_t) t] = -1;
                    }
                    if (track.externalMidiPort >= 0 && ! externalMidiOutScratch[(size_t) t].isEmpty())
                    {
                        for (const auto meta : externalMidiOutScratch[(size_t) t])
                        {
                            const double eventTimeMs = blockNowMs
                                + (sampleRate > 0.0
                                       ? (double) meta.samplePosition * 1000.0 / sampleRate
                                       : 0.0);
                            sink->pushMessage (track.externalMidiPort, track.externalMidiChannel,
                                               meta.getMessage(), eventTimeMs);
                        }
                        externalMidiOutScratch[(size_t) t].clear();
                    }
                }
            }

            // Sum active hardware audio insert sends into non-overlapping
            // physical output channels of the device buffer.
            if (! offline && deviceOutput != nullptr && hardwareSendActive[(size_t) t])
            {
                const auto& hw = track.hwInsert;
                const int width = hw.numChannels == 1 ? 1 : 2;
                const int devCh = deviceOutput->getNumChannels();
                const int copySamples = juce::jmin (numSamples, deviceOutput->getNumSamples());
                for (int c = 0; c < width; ++c)
                {
                    const int outCh = hw.outChannel + c;
                    const bool overlapsMain = outCh >= mainOffset
                                           && outCh < mainOffset + numChannels;
                    const bool overlapsCue  = cueOutput != nullptr && cueOffset >= 0
                                           && outCh >= cueOffset
                                           && outCh < cueOffset + cueOutput->getNumChannels();
                    if (outCh >= 0 && outCh < devCh && ! overlapsMain && ! overlapsCue)
                        deviceOutput->addFrom (outCh, 0, hardwareSendScratch[(size_t) t],
                                               c, 0, copySamples);
                }
                hardwareSendActive[(size_t) t] = false;
            }

            // Plugin auxiliary buses are pre-fader outputs of their producer,
            // and therefore reach their dedicated mixer tracks before sends.
            const auto& aux = pluginAuxBuffers[(size_t) t];
            for (const auto& slot : track.plugins)
                for (const auto& route : slot.outputRoutes)
                    if (route.destIndex >= 0 && route.destIndex < trackCount
                        && route.storageChannel() >= 0
                        && route.storageChannel() < aux.getNumChannels())
                    {
                        auto& dest = trackBuffers[(size_t) route.destIndex];
                        const int storage = route.storageChannel();
                        if (route.numChannels == 1)
                            for (int ch = 0; ch < 2; ++ch)
                                dest.addFrom (ch, 0, aux, storage,
                                              0, numSamples);
                        else if (storage + 1 < aux.getNumChannels())
                            for (int ch = 0; ch < 2; ++ch)
                                dest.addFrom (ch, 0, aux, storage + ch,
                                              0, numSamples);
                    }

            const auto& pre = preFaderBuffers[(size_t) t];
            for (const auto& send : track.sends)
                if (send.preFader && send.destIndex >= 0 && send.destIndex < trackCount)
                {
                    float pl = 1.0f, pr = 1.0f;
                    SendTap::balanceGains (send.pan, pl, pr);
                    const float gain = juce::Decibels::decibelsToGain (
                        send.levelAuto.empty() ? send.levelDb
                                               : automation::evaluate (send.levelAuto,
                                                                       blockStartSec));
                    trackBuffers[(size_t) send.destIndex].addFrom (
                        0, 0, pre, 0, 0, numSamples, gain * pl);
                    trackBuffers[(size_t) send.destIndex].addFrom (
                        1, 0, pre, 1, 0, numSamples, gain * pr);
                }

            if (! offline && track.pfl)
                for (int ch = 0; ch < 2; ++ch)
                    pflBus.addFrom (ch, 0, pre, ch, 0, numSamples);

            for (const auto& send : track.sends)
                if (! send.preFader && send.destIndex >= 0 && send.destIndex < trackCount)
                {
                    float pl = 1.0f, pr = 1.0f;
                    SendTap::balanceGains (send.pan, pl, pr);
                    const float gain = juce::Decibels::decibelsToGain (
                        send.levelAuto.empty() ? send.levelDb
                                               : automation::evaluate (send.levelAuto,
                                                                       blockStartSec));
                    const auto& post = postFaderBuffers[(size_t) t];
                    trackBuffers[(size_t) send.destIndex].addFrom (
                        0, 0, post, 0, 0, numSamples, gain * pl);
                    trackBuffers[(size_t) send.destIndex].addFrom (
                        1, 0, post, 1, 0, numSamples, gain * pr);
                }

            // 6) Main output: into the routed track, or the master sum.
            if (track.outputIndex >= 0 && track.outputIndex < trackCount)
            {
                for (int ch = 0; ch < 2; ++ch)
                    trackBuffers[(size_t) track.outputIndex]
                        .addFrom (ch, 0, buf, ch, 0, numSamples);
            }
            else
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    buffer.addFrom (ch, 0, buf, juce::jmin (ch, 1), 0, numSamples);
            }
        };

        auto invokeTrack = +[] (void* object, int trackIndex,
                                TrackRenderScratch& scratch)
        {
            (*static_cast<decltype (renderTrackNode)*> (object)) (trackIndex, scratch);
        };

        // Snapshots built by the app carry dependency levels. Hand-built legacy
        // test/offline snapshots retain the exact serial renderOrder fallback.
        if (! state->renderLevels.empty())
        {
            for (const auto& level : state->renderLevels)
            {
                dispatchRenderLevel (level.data(), (int) level.size(),
                                     &renderTrackNode, invokeTrack);
                for (int t : level)
                    reduceTrackOutputs (t);
            }
        }
        else
        {
            for (int t : state->renderOrder)
            {
                dispatchRenderLevel (&t, 1, &renderTrackNode, invokeTrack);
                reduceTrackOutputs (t);
            }
        }

        for (int t = trackCount; t < maxTracks; ++t)
        {
            trackPeaks[(size_t) t].store (0.0f);
            trackRms[(size_t) t].store (0.0f);
        }

        // A bus/return stem is the processed channel itself, not a soloed
        // approximation of the sources feeding it. Keep the full graph running
        // so sends and nested routing reach the target, then replace the master
        // sum with this exact track buffer. The dedicated tap bypasses PFL and
        // the Master chain/fader below; otherwise a stem/freeze would print
        // processing that its destination will apply again.
        const int activeExportTap = exportTrackTap.load (std::memory_order_relaxed);
        const bool hasExportTap = activeExportTap >= 0 && activeExportTap < trackCount;
        if (hasExportTap)
        {
            const int tap = activeExportTap;
            const auto& tapped = exportTrackTapPreFader.load (std::memory_order_relaxed)
                                   ? exportPreFaderBuffers[(size_t) tap]
                                   : trackBuffers[(size_t) tap];
            buffer.clear();
            for (int ch = 0; ch < numChannels; ++ch)
                buffer.addFrom (ch, 0, tapped,
                                juce::jmin (ch, 1), 0, numSamples);
        }

        // A dedicated cue pair receives PFL without touching the master mix
        // and bypasses the master chain. With only one stereo output, retain
        // the old fallback: PFL replaces the mix before the master chain.
        {
            bool anyPfl = false;
            for (int i = 0; i < trackCount; ++i)
                anyPfl = anyPfl || state->tracks[(size_t) i].pfl;

            if (! offline && anyPfl && ! hasExportTap)
            {
                if (cueOutput != nullptr && cueOutput->getNumSamples() == numSamples)
                {
                    const int cueChannels = cueOutput->getNumChannels();
                    for (int i = 0; i < numSamples; ++i)
                    {
                        const float g = cueGain.getNextValue();
                        for (int ch = 0; ch < cueChannels; ++ch)
                            cueOutput->setSample (
                                ch, i, pflBus.getSample (juce::jmin (ch, 1), i) * g);
                    }
                }
                else
                {
                    buffer.clear();
                    for (int i = 0; i < numSamples; ++i)
                    {
                        const float g = cueGain.getNextValue();
                        for (int ch = 0; ch < numChannels; ++ch)
                            buffer.setSample (
                                ch, i, pflBus.getSample (juce::jmin (ch, 1), i) * g);
                    }
                }
            }
            else
            {
                cueGain.skip (numSamples);
            }
        }

        // Master insert chain: process the master sum (pre-fader), in order.
        if (state != nullptr && ! hasExportTap)
        {
            for (const auto& slot : state->masterPlugins)
            {
                if (slot.bypassed || ! slot.isValid())
                    continue;
                for (const auto& pa : slot.paramAutos)
                {
                    if (pa.paramIndex >= 0 && pa.paramIndex < slot.getParameterCount())
                    {
                        const float base = pa.points.empty()
                            ? pa.baseValue
                            : automation::evaluate (pa.points, blockStartSec);
                        const float trim = pa.trimPoints.empty()
                            ? 0.0f
                            : automation::evaluate (pa.trimPoints, blockStartSec);
                        slot.setParameterValue (
                            pa.paramIndex, juce::jlimit (0.0f, 1.0f, base + trim));
                    }
                }
                juce::MidiBuffer noMidi;
                const bool ok = slot.processBlock (buffer, noMidi, enginePlayHead.info,
                                                   offline, offlineSerial);
                if (! ok && offline)
                    offlinePluginFailure.store (true, std::memory_order_release);
            }
        }

        // Master gain + meter (per-channel peak for the L/R master meter),
        // plus the correlation accumulators for the phase meter.
        float mPeak = 0.0f, mPeakL = 0.0f, mPeakR = 0.0f;
        double sumLR = 0.0, sumLL = 0.0, sumRR = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = hasExportTap ? 1.0f : masterGain.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto* d = buffer.getWritePointer (ch);
                d[i] *= g;
                const float a = std::abs (d[i]);
                mPeak = juce::jmax (mPeak, a);
                if (ch == 0) mPeakL = juce::jmax (mPeakL, a);
                else         mPeakR = juce::jmax (mPeakR, a);
            }
            if (numChannels >= 2)
            {
                const float lv = buffer.getSample (0, i), rv = buffer.getSample (1, i);
                sumLR += (double) lv * rv;
                sumLL += (double) lv * lv;
                sumRR += (double) rv * rv;
            }
        }
        if (hasExportTap)
            masterGain.skip (numSamples); // keep live smoothing time continuous

        // True peak + goniometer feed. Both walk the finished master buffer, so
        // they see exactly what leaves the app (before the monitor section,
        // which is a listening aid rather than part of the mix).
        if (numChannels >= 2)
        {
            float tp = masterTruePeak.load (std::memory_order_relaxed);
            int w  = gonioWrite.load (std::memory_order_relaxed);
            int tw = tunerWrite.load (std::memory_order_relaxed);
            const auto* l = buffer.getReadPointer (0);
            const auto* r = buffer.getReadPointer (1);

            for (int i = 0; i < numSamples; ++i)
            {
                tp = juce::jmax (tp, std::abs (l[i]), std::abs (r[i]));

                // Three points between this sample and the next, by cubic
                // interpolation over the four samples around them. Only when
                // there IS a next sample - the block boundary is handled by the
                // next block's own first sample.
                if (i + 2 < numSamples && i >= 1)
                {
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const auto* d = ch == 0 ? l : r;
                        const float a0 = d[i - 1], a1 = d[i], a2 = d[i + 1], a3 = d[i + 2];
                        for (int sub = 1; sub < 4; ++sub)
                        {
                            const float t = (float) sub * 0.25f;
                            // Catmull-Rom: cheap, and overshoots slightly on
                            // transients - which errs toward warning, the right
                            // direction for a meter you trust before exporting.
                            const float v = 0.5f * ((2.0f * a1)
                                          + (-a0 + a2) * t
                                          + (2.0f * a0 - 5.0f * a1 + 4.0f * a2 - a3) * t * t
                                          + (-a0 + 3.0f * a1 - 3.0f * a2 + a3) * t * t * t);
                            tp = juce::jmax (tp, std::abs (v));
                        }
                    }
                }

                // Goniometer: decimate to keep the ring covering a useful span
                // of time rather than one millisecond of it.
                if ((i & 7) == 0)
                {
                    gonioL[(size_t) w].store (l[i], std::memory_order_relaxed);
                    gonioR[(size_t) w].store (r[i], std::memory_order_relaxed);
                    w = (w + 1) % gonioSize;
                }

                // Tuner ring: mono sum, every sample. Two relaxed stores per
                // sample, no branching - cheap enough to leave always on rather
                // than adding a mode the audio thread has to check.
                tunerRing[(size_t) tw].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed);
                tw = (tw + 1) % tunerSize;
            }
            masterTruePeak.store (tp, std::memory_order_relaxed);
            gonioWrite.store (w, std::memory_order_relaxed);
            tunerWrite.store (tw, std::memory_order_relaxed);
        }

        // Pearson correlation of L and R over this block: +1 = mono-identical,
        // 0 = unrelated, -1 = one side is the other inverted (mono sum will
        // cancel). Silence has no phase to speak of, so it reports +1 rather
        // than jittering on denormal noise.
        {
            const double denom = std::sqrt (sumLL * sumRR);
            masterCorrelation.store (denom > 1.0e-12
                ? (float) juce::jlimit (-1.0, 1.0, sumLR / denom) : 1.0f,
                std::memory_order_relaxed);
        }
        masterPeak.store (mPeak);
        if (mPeak >= 1.0f)
            masterClipped.store (true, std::memory_order_relaxed);
        masterPeakL.store (mPeakL);
        masterPeakR.store (numChannels > 1 ? mPeakR : mPeakL);
        updateLoudness (buffer, numSamples);

        // Real-time resampling taps the finished post-fader bus buffer or the
        // post-master-chain mix. All lanes advance through one preallocated
        // FIFO, keeping multiple armed resample tracks sample-locked without
        // any allocation, file I/O or waiting in the callback.
        const int resampleCount = juce::jmin (
            maxResampleTargets, (int) state->resampleSourceIndices.size());
        bool claimedResampleWriter = false;
        bool writeResample = false;
        if (captureRecordBlock && resampleCount > 0
            && recording.load (std::memory_order_acquire))
        {
            recordIoWriters.fetch_add (1, std::memory_order_acq_rel);
            claimedResampleWriter = true;
            writeResample = recording.load (std::memory_order_acquire)
                && recordingGeneration.load (std::memory_order_acquire)
                    == captureRecordGeneration;
        }
        if (writeResample)
        {
            int start1, size1, start2, size2;
            resampleFifo.prepareToWrite (numSamples, start1, size1, start2, size2);
            if (size1 + size2 < numSamples)
            {
                recordOverflowed.store (true);
            }
            else
            {
                for (int slot = 0; slot < resampleCount; ++slot)
                {
                    const int sourceIndex = state->resampleSourceIndices[(size_t) slot];
                    const juce::AudioBuffer<float>* source = nullptr;
                    int latency = 0;
                    if (sourceIndex == -1)
                    {
                        source = &buffer;
                        latency = state->masterOutputLatencySamples;
                    }
                    else if (sourceIndex >= 0 && sourceIndex < trackCount)
                    {
                        source = &trackBuffers[(size_t) sourceIndex];
                        latency = state->tracks[(size_t) sourceIndex].captureLatencySamples;
                    }
                    resampleLatencyA[(size_t) slot].store (latency,
                                                           std::memory_order_relaxed);

                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const int destChannel = slot * 2 + ch;
                        const int sourceChannel = source != nullptr
                            ? juce::jmin (ch, source->getNumChannels() - 1) : -1;
                        if (source != nullptr && sourceChannel >= 0)
                        {
                            if (size1 > 0)
                                resampleRing.copyFrom (destChannel, start1, *source,
                                                       sourceChannel, 0, size1);
                            if (size2 > 0)
                                resampleRing.copyFrom (destChannel, start2, *source,
                                                       sourceChannel, size1, size2);
                        }
                        else
                        {
                            if (size1 > 0) resampleRing.clear (destChannel, start1, size1);
                            if (size2 > 0) resampleRing.clear (destChannel, start2, size2);
                        }
                    }
                }
                resampleFifo.finishedWrite (size1 + size2);
            }
        }
        if (claimedResampleWriter)
            recordIoWriters.fetch_sub (1, std::memory_order_release);
        captureRecordBlock = false;

        if (! offline)
        {
            renderPreview (buffer);   // audition rides on top, outside the mix

            // Input monitoring: hear what's being recorded, outside the mix path
            // (so the master fader can't accidentally feed back the input).
            if (monitorInput.load() && lowLatencyMonitoring.load (std::memory_order_relaxed))
                for (int ch = 0; ch < numChannels; ++ch)
                    buffer.addFrom (ch, 0, monitorScratch, juce::jmin (ch, 1), 0, numSamples);

            renderCalibrationBurst (buffer);
            auto& clickTarget = metronomeToCue.load (std::memory_order_relaxed)
                                    && cueOutput != nullptr ? *cueOutput : buffer;
            renderMetronome (clickTarget, numSamples, playheadSamples, state);
            processHardwarePing (deviceOutput, mainOffset, numChannels,
                                 cueOutput, cueOffset, numSamples);
        }

        // Monitor section - the very last thing before the device, after every
        // meter and the LUFS tap, so what you SEE stays the true mix while what
        // you HEAR is the check you asked for.
        {
            const bool mono = monitorMonoA.load (std::memory_order_relaxed);
            const int  solo = monitorSoloA.load (std::memory_order_relaxed);
            const float monitorGain = getMonitorOutputGain();

            if ((mono || solo != 0) && numChannels >= 2)
            {
                auto* l = buffer.getWritePointer (0);
                auto* r = buffer.getWritePointer (1);

                for (int i = 0; i < numSamples; ++i)
                {
                    float outL = l[i], outR = r[i];
                    if (solo == 1)      outR = outL;
                    else if (solo == 2) outL = outR;
                    if (mono)
                    {
                        // The standard (L+R)/2 fold: centred material keeps its
                        // level exactly, hard-panned material drops - which is
                        // precisely the information a mono check is for.
                        outL = outR = (outL + outR) * 0.5f;
                    }
                    l[i] = outL * monitorGain;
                    r[i] = outR * monitorGain;
                }
            }
            else if (monitorGain != 1.0f)
            {
                // Also handles a one-channel device. Reference and DIM are
                // output controls; neither should disappear merely because a
                // stereo check is unavailable.
                buffer.applyGain (monitorGain);
            }
        }

        diskProtectionLevel.store (
            diskProtectionThisBlock.load (std::memory_order_relaxed),
            std::memory_order_relaxed);

        if (isPlaying)
            playheadSamples += numSamples;
        playheadSeconds.store ((double) playheadSamples / sampleRate);

        // CPU load: time spent here against the wall-clock time this block
        // represents. Smoothed 1:8 - a raw per-block figure jitters so hard it
        // is unreadable, and the number people want is "am I close to the edge",
        // not "what did that one block cost". Only live blocks count: an
        // export or analysis runs this on its own thread, as fast as it can,
        // while the device plays silence, so its blocks have no deadline and
        // counting them showed overruns nobody heard (and skewed the load).
        if (! offline && sampleRate > 0.0 && numSamples > 0)
        {
            const double elapsed = juce::Time::highResolutionTicksToSeconds (
                juce::Time::getHighResolutionTicks() - startTicks);
            const double budget = (double) numSamples / sampleRate;
            const float load = (float) (elapsed / budget);

            cpuLoad.store (cpuLoad.load (std::memory_order_relaxed) * 0.875f + load * 0.125f,
                           std::memory_order_relaxed);

            // Overran the budget: the device had to wait on us, which is what a
            // dropout IS. Counted rather than flagged, so "it glitched twice in
            // an hour" and "it is glitching constantly" look different.
            if (load > 1.0f)
                overrunCount.fetch_add (1, std::memory_order_relaxed);
        }
    }

    void PlaybackEngine::processHardwarePing (juce::AudioBuffer<float>* deviceOutput,
                                              int mainOffset, int mainChannels,
                                              const juce::AudioBuffer<float>* cueOutput,
                                              int cueOffset, int numSamples) noexcept
    {
        if (hwPingCancelReq.exchange (false, std::memory_order_acq_rel))
        {
            hwPingActive = false;
            hwPingEmitted = false;
            hwPingDetectingPeak = false;
        }

        if (hwPingStartReq.exchange (false, std::memory_order_acq_rel))
        {
            hwPingOutCh = hwPingOutChA.load (std::memory_order_relaxed);
            hwPingInCh  = hwPingInChA.load (std::memory_order_relaxed);
            hwPingActive = true;
            hwPingEmitted = false;
            hwPingElapsed = 0;
            hwPingDetectingPeak = false;
            hwPingCandidateStart = 0;
            hwPingCandidateSamples = 0;
            hwPingCandidatePeak = 0.0f;
            hwPingCandidateBuf.fill (0.0f);
            hwPingMaxWindow = juce::jlimit (256, 48000,
                                            (int) std::llround (sampleRate * 0.25));
        }

        if (! hwPingActive)
            return;

        auto finishFailed = [&] () noexcept
        {
            hwPingActive = false;
            hwPingEmitted = false;
            hwPingStateA.store ((int) HardwarePingResult::State::failed,
                                std::memory_order_release);
        };

        auto finishCandidate = [&] () noexcept
        {
            int onsetOffset = 0;
            const float halfPeak = 0.5f * hwPingCandidatePeak;
            for (int k = 0; k < hwPingCandidateSamples; ++k)
            {
                if (hwPingCandidateBuf[(size_t) k] >= halfPeak)
                {
                    onsetOffset = k;
                    break;
                }
            }
            const int measured = juce::jmax (0, hwPingCandidateStart + onsetOffset);
            hwPingLatencyA.store (measured, std::memory_order_relaxed);
            hwPingPeakA.store (hwPingCandidatePeak, std::memory_order_relaxed);
            hwPingStateA.store ((int) HardwarePingResult::State::complete,
                                std::memory_order_release);
            hwPingActive = false;
            hwPingEmitted = false;
        };

        if (deviceOutput == nullptr || numSamples <= 0)
        {
            finishFailed();
            return;
        }

        const int devCh = deviceOutput->getNumChannels();
        const int devSamples = juce::jmin (numSamples, deviceOutput->getNumSamples());
        const bool overlapsMain = hwPingOutCh >= mainOffset
                               && hwPingOutCh < mainOffset + mainChannels;
        const bool overlapsCue  = cueOutput != nullptr && cueOffset >= 0
                               && hwPingOutCh >= cueOffset
                               && hwPingOutCh < cueOffset + cueOutput->getNumChannels();
        const bool validOut = hwPingOutCh >= 0 && hwPingOutCh < devCh
                           && ! overlapsMain && ! overlapsCue;
        const bool validIn  = hwPingInCh >= 0
                           && hwPingInCh < hardwareInputScratch.getNumChannels();

        if (! validOut || ! validIn)
        {
            finishFailed();
            return;
        }

        // Keep the ping send channel isolated from track audio throughout the test.
        deviceOutput->clear (hwPingOutCh, 0, devSamples);

        if (! hwPingEmitted)
        {
            // DC-balanced 4-sample bipolar impulse (+0.5, +0.5, -0.5, -0.5).
            static constexpr float pulse[4] = { 0.5f, 0.5f, -0.5f, -0.5f };
            auto* outPtr = deviceOutput->getWritePointer (hwPingOutCh);
            const int pulseLen = juce::jmin (4, devSamples);
            for (int i = 0; i < pulseLen; ++i)
                outPtr[i] = pulse[i];

            hwPingEmitted = true;
            hwPingElapsed = numSamples;
            return;
        }

        // Scan this block's captured input channel for the returned impulse.
        if (hwPingInCh < hardwareInputCapturedChannels)
        {
            const int inSamples = juce::jmin (numSamples,
                                              hardwareInputScratch.getNumSamples());
            const auto* inPtr = hardwareInputScratch.getReadPointer (hwPingInCh);
            constexpr float detectThreshold = 0.04f;

            for (int i = 0; i < inSamples; ++i)
            {
                const float mag = std::abs (inPtr[i]);
                if (! hwPingDetectingPeak)
                {
                    if (mag >= detectThreshold)
                    {
                        hwPingDetectingPeak = true;
                        hwPingCandidateStart = hwPingElapsed + i;
                        hwPingCandidatePeak = mag;
                        hwPingCandidateBuf[0] = mag;
                        hwPingCandidateSamples = 1;
                    }
                }
                else
                {
                    if (hwPingCandidateSamples < (int) hwPingCandidateBuf.size())
                    {
                        hwPingCandidateBuf[(size_t) hwPingCandidateSamples++] = mag;
                        hwPingCandidatePeak = juce::jmax (hwPingCandidatePeak, mag);
                    }
                    if (hwPingCandidateSamples >= (int) hwPingCandidateBuf.size())
                    {
                        finishCandidate();
                        return;
                    }
                }
            }
        }

        hwPingElapsed += numSamples;
        if (hwPingElapsed >= hwPingMaxWindow)
        {
            if (hwPingDetectingPeak && hwPingCandidateSamples > 0)
                finishCandidate();
            else
                finishFailed();
        }
    }

    // Clears what every in-process plug-in holds (reverb and delay tails,
    // filter memory, envelopes, gain reduction). Not for the device's thread:
    // a hosted plug-in's reset may reactivate it and allocate. Out-of-process
    // plug-ins are reset by their worker at each offline pass instead.
    void PlaybackEngine::resetPluginStates (const EngineState& state) noexcept
    {
        auto resetSlot = [] (const PluginSlot& slot)
        {
            if (slot.renderProxy != nullptr || slot.instance == nullptr)
                return;
            const juce::ScopedLock lock (slot.instance->getCallbackLock());
            slot.instance->reset();
        };
        for (const auto& track : state.tracks)
            for (const auto& slot : track.plugins)
                resetSlot (slot);
        for (const auto& slot : state.masterPlugins)
            resetSlot (slot);
    }

    void PlaybackEngine::endOfflineRender() noexcept
    {
        // Still the render's thread, with the device held off: hand live
        // playback effects without the render's tails in them.
        if (const auto* state = exchange.acquire())
            resetPluginStates (*state);
        offlineRendering.store (false, std::memory_order_release);
    }

    // A short sine "tick" on every beat while playing — higher on the bar's
    // downbeat. Detected sample-accurately so it stays locked to the grid.
    void PlaybackEngine::renderMetronome (juce::AudioBuffer<float>& buffer, int numSamples,
                                          juce::int64 basePos, const EngineState* state,
                                          bool always)
    {
        if ((! metronomeOn.load() && ! always) || ! playing.load())
        {
            clickSample   = -1;
            lastClickPulse = -1;
            return;
        }

        if (clickDown.getNumSamples() == 0)
            return;

        const int numCh = buffer.getNumChannels();
        const int subdivision = metronomeSubdivision.load (std::memory_order_relaxed);
        const float level = juce::Decibels::decibelsToGain (
            metronomeLevelDb.load (std::memory_order_relaxed));

        for (int i = 0; i < numSamples; ++i)
        {
            const double tSec = (double) (basePos + i) / sampleRate;
            int pulseIndex = 0;
            int pulseInBeat = 0;
            bool accent = false;
            if (state != nullptr && tSec >= 0.0)
            {
                const double q = state->tempoMap.toQuarters (tSec);
                const auto bb = state->timeSignatureMap.toBarBeatAtQuarter (q);
                const double beatStart = state->timeSignatureMap.beatStartAtOrBefore (q);
                const double beatLength = state->timeSignatureMap.quartersPerBeatAt (q);
                const double beatFraction = juce::jlimit (
                    0.0, 0.999999999, (q - beatStart) / beatLength);
                pulseInBeat = juce::jlimit (0, subdivision - 1,
                    (int) std::floor (beatFraction * subdivision + 1.0e-10));
                pulseIndex = (((bb.bar - 1) * 32 + (bb.beat - 1)) * subdivision)
                           + pulseInBeat;
                accent = bb.beat == 1 && pulseInBeat == 0;
            }
            else
            {
                // Count-in can run before song time zero. Use the start tempo
                // and meter there; the map itself deliberately starts at zero.
                const double tempo = state != nullptr ? state->tempoMap.bpmAtQuarter (0.0)
                                                      : juce::jmax (1.0, bpm.load());
                const auto ts = state != nullptr ? state->timeSignatureMap.atQuarter (0.0)
                                                 : music::TimeSig { juce::jmax (1, tsNum.load()),
                                                                    tsDen.load() < 1 ? 4 : tsDen.load() };
                const double beatSec = (60.0 / tempo) * 4.0 / (double) ts.den;
                pulseIndex = (int) std::floor (tSec / (beatSec / subdivision));
                pulseInBeat = ((pulseIndex % subdivision) + subdivision) % subdivision;
                const int beatIndex = (int) std::floor (tSec / beatSec);
                accent = ((beatIndex % ts.num) + ts.num) % ts.num == 0
                      && pulseInBeat == 0;
            }
            if (pulseIndex != lastClickPulse)
            {
                lastClickPulse = pulseIndex;
                clickSample   = 0;                        // restart the tick
                clickKind     = accent ? 2 : pulseInBeat == 0 ? 1 : 0;
            }

            // Play the pre-rendered tick (rendered in prepare(); no synthesis or
            // allocation here — just a sample read).
            const auto& tick = clickKind == 2 ? clickDown
                             : clickKind == 1 ? clickOff : clickSubdivision;
            if (clickSample >= 0 && clickSample < tick.getNumSamples())
            {
                const float kindGain = clickKind == 0 ? 0.62f : 1.0f;
                const float s = tick.getSample (0, clickSample++) * level * kindGain;
                for (int ch = 0; ch < numCh; ++ch)
                    buffer.getWritePointer (ch)[i] += s;
            }
        }
    }

    void PlaybackEngine::releasePendingNoteIfActive (int trackIndex, int note, int channel,
                                                     int atSample, juce::MidiBuffer& midi) noexcept
    {
        auto& offs = pendingOffs[(size_t) trackIndex];
        for (auto& o : offs)
        {
            if (o.note == note && o.channel == channel)
            {
                const int offAt = o.samplesLeft < (juce::int64) atSample
                                ? juce::jmax (0, (int) o.samplesLeft)
                                : atSample;
                midi.addEvent (juce::MidiMessage::noteOff (o.channel, o.note), offAt);
                o.note = -1;
            }
        }
    }

    void PlaybackEngine::schedulePendingOff (int trackIndex, int note, int channel,
                                             juce::int64 samplesLeft, int atSample,
                                             juce::MidiBuffer& midi) noexcept
    {
        auto& offs = pendingOffs[(size_t) trackIndex];

        PendingOff* free    = nullptr;
        PendingOff* soonest = &offs[0];
        for (auto& o : offs)
        {
            if (o.note < 0) { free = &o; break; }
            if (o.samplesLeft < soonest->samplesLeft)
                soonest = &o;
        }

        if (free == nullptr)
        {
            // Pool full (>64 overlapping notes): steal the soonest-to-expire
            // slot — release its note NOW rather than leave the new one with
            // no off at all (slightly early release beats a stuck voice).
            midi.addEvent (juce::MidiMessage::noteOff (soonest->channel, soonest->note), atSample);
            free = soonest;
        }

        free->note        = note;
        free->channel     = channel;
        free->samplesLeft = samplesLeft;
    }

    void PlaybackEngine::applyPdcDelay (int trackIndex, juce::AudioBuffer<float>& buf,
                                        juce::AudioBuffer<float>& preFader,
                                        int delaySamples, int numSamples)
    {
        // Write the fresh block into the ring, read back the block from
        // `delaySamples` ago. Two-segment copies handle the wrap.
        auto& ring = pdcRings[(size_t) trackIndex];
        const int size = ring.getNumSamples();
        const int writePos = pdcWritePos[(size_t) trackIndex];
        const int readPos = (writePos - juce::jmin (delaySamples, size - numSamples)
                             + size) % size;

        auto shiftPair = [&] (juce::AudioBuffer<float>& source, int ringChannel)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                const int rc = ringChannel + ch;
                const int w1 = juce::jmin (numSamples, size - writePos);
                ring.copyFrom (rc, writePos, source, ch, 0, w1);
                if (w1 < numSamples)
                    ring.copyFrom (rc, 0, source, ch, w1, numSamples - w1);

                const int r1 = juce::jmin (numSamples, size - readPos);
                source.copyFrom (ch, 0, ring, rc, readPos, r1);
                if (r1 < numSamples)
                    source.copyFrom (ch, r1, ring, rc, 0, numSamples - r1);
            }
        };
        shiftPair (buf, 0);
        shiftPair (preFader, 2);

        // After a seek/snapshot swap the ring still contains old audio. Mask the
        // portion whose history has not been rebuilt yet instead of clearing the
        // complete preallocated rings in the realtime callback.
        const int validBefore = pdcValidSamples[(size_t) trackIndex];
        const int unavailable = juce::jlimit (0, numSamples, delaySamples - validBefore);
        if (unavailable > 0)
        {
            buf.clear (0, unavailable);
            preFader.clear (0, unavailable);
        }
        pdcValidSamples[(size_t) trackIndex] = juce::jmin (
            delaySamples, validBefore + numSamples);

        pdcWritePos[(size_t) trackIndex] = (writePos + numSamples) % size;
    }

    static float energyToLufs (double meanSquare) noexcept
    {
        return juce::jmax (-70.0f,
            -0.691f + 10.0f * std::log10 ((float) meanSquare + 1.0e-12f));
    }

    static int loudnessBinFor (float lufs) noexcept
    {
        return juce::jlimit (0, 800,
                            juce::roundToInt ((lufs + 70.0f) * 10.0f));
    }

    static float lufsForBin (int bin) noexcept
    {
        return -70.0f + 0.1f * (float) bin;
    }

    static double energyForLufs (float lufs) noexcept
    {
        return std::pow (10.0, ((double) lufs + 0.691) / 10.0);
    }

    void PlaybackEngine::resetLoudnessState() noexcept
    {
        // The K-weighting filters too: their memory of the last audio would
        // ring into the first block and read as -50 LUFS of silence.
        for (auto& f : kShelf) f.reset();
        for (auto& f : kHpf)   f.reset();
        lufsMeanSq = shortTermMeanSq = 0.0;
        vuPole1.fill (0.0);
        vuPole2.fill (0.0);
        momentaryLufs.store (-70.0f, std::memory_order_relaxed);
        shortTermLufs.store (-70.0f, std::memory_order_relaxed);
        masterVuL.store (0.0f, std::memory_order_relaxed);
        masterVuR.store (0.0f, std::memory_order_relaxed);
        resetProgramLoudnessState();
    }

    void PlaybackEngine::resetProgramLoudnessState() noexcept
    {
        integratedHistogram.fill (0);
        lraHistogram.fill (0);
        loudnessGateEnergy = 0.0;
        loudnessGateSamples = 0;
        shortTermSamplesSeen = 0;
        lraSamplesUntilSnapshot = (juce::int64) std::llround (3.0 * sampleRate);
        integratedLufs.store (-70.0f, std::memory_order_relaxed);
        loudnessRange.store (0.0f, std::memory_order_relaxed);
    }

    void PlaybackEngine::updateIntegratedLoudness (float windowLufs) noexcept
    {
        if (windowLufs <= -70.0f)
            return;   // EBU absolute gate

        auto& bin = integratedHistogram[(size_t) loudnessBinFor (windowLufs)];
        if (bin != 0xffffffffu) ++bin;

        double ungatedEnergy = 0.0, ungatedCount = 0.0;
        for (int i = 0; i < loudnessBinCount; ++i)
            if (const auto count = integratedHistogram[(size_t) i]; count > 0)
            {
                ungatedEnergy += energyForLufs (lufsForBin (i)) * (double) count;
                ungatedCount += (double) count;
            }
        if (ungatedCount <= 0.0)
            return;

        const float ungatedLufs = energyToLufs (ungatedEnergy / ungatedCount);
        const float relativeGate = juce::jmax (-70.0f, ungatedLufs - 10.0f);
        double gatedEnergy = 0.0, gatedCount = 0.0;
        for (int i = loudnessBinFor (relativeGate); i < loudnessBinCount; ++i)
            if (const auto count = integratedHistogram[(size_t) i]; count > 0)
            {
                gatedEnergy += energyForLufs (lufsForBin (i)) * (double) count;
                gatedCount += (double) count;
            }
        if (gatedCount > 0.0)
            integratedLufs.store (energyToLufs (gatedEnergy / gatedCount),
                                  std::memory_order_relaxed);
    }

    void PlaybackEngine::updateLoudnessRange (float shortLufs) noexcept
    {
        if (shortLufs <= -70.0f)
            return;
        auto& bin = lraHistogram[(size_t) loudnessBinFor (shortLufs)];
        if (bin != 0xffffffffu) ++bin;

        const float gate = juce::jmax (
            -70.0f, integratedLufs.load (std::memory_order_relaxed) - 20.0f);
        const int firstBin = loudnessBinFor (gate);
        juce::uint64 total = 0;
        for (int i = firstBin; i < loudnessBinCount; ++i)
            total += lraHistogram[(size_t) i];
        if (total < 2)
        {
            loudnessRange.store (0.0f, std::memory_order_relaxed);
            return;
        }

        const auto lowTarget  = juce::jmax<juce::uint64> (1, (total + 9) / 10);
        const auto highTarget = juce::jmax<juce::uint64> (1, (total * 95 + 99) / 100);
        juce::uint64 cumulative = 0;
        int lowBin = firstBin, highBin = firstBin;
        bool foundLow = false;
        for (int i = firstBin; i < loudnessBinCount; ++i)
        {
            cumulative += lraHistogram[(size_t) i];
            if (! foundLow && cumulative >= lowTarget)
            {
                lowBin = i;
                foundLow = true;
            }
            if (cumulative >= highTarget)
            {
                highBin = i;
                break;
            }
        }
        loudnessRange.store (juce::jmax (0.0f, lufsForBin (highBin) - lufsForBin (lowBin)),
                             std::memory_order_relaxed);
    }

    void PlaybackEngine::updateLoudness (const juce::AudioBuffer<float>& buffer, int numSamples) noexcept
    {
        if (allLoudnessResetRequested.exchange (false, std::memory_order_acq_rel))
        {
            loudnessResetRequested.store (false, std::memory_order_relaxed);
            resetLoudnessState();
        }
        else if (loudnessResetRequested.exchange (false, std::memory_order_acq_rel))
            resetProgramLoudnessState();

        // K-weight both channels once, then feed the same BS.1770 energy into
        // 400 ms momentary, 3 s short-term and bounded histogram accumulators.
        const int chans = juce::jmin (2, buffer.getNumChannels());
        double sumSq = 0.0;
        // A critically damped two-pole step reaches 99% at about 6.64 time
        // constants. 45.2 ms per pole therefore gives the classic 300 ms VU
        // rise without storing a sliding window. Mean-absolute sine is scaled
        // back to RMS so a -18 dBFS sine reads 0 VU.
        constexpr double meanAbsoluteSineToRms = 1.1107207345395915;
        for (int ch = 0; ch < chans; ++ch)
        {
            const auto* d = buffer.getReadPointer (ch);
            for (int i = 0; i < numSamples; ++i)
            {
                const double rectified = std::abs ((double) d[i]) * meanAbsoluteSineToRms;
                vuPole1[(size_t) ch] = rectified
                                      + vuCoefficient * (vuPole1[(size_t) ch] - rectified);
                vuPole2[(size_t) ch] = vuPole1[(size_t) ch]
                                      + vuCoefficient
                                        * (vuPole2[(size_t) ch] - vuPole1[(size_t) ch]);
                const float k = kHpf[(size_t) ch].process (kShelf[(size_t) ch].process (d[i]));
                sumSq += (double) k * k;
            }
        }
        if (chans > 0)
        {
            masterVuL.store ((float) vuPole2[0], std::memory_order_relaxed);
            masterVuR.store ((float) vuPole2[(size_t) (chans > 1 ? 1 : 0)],
                             std::memory_order_relaxed);
        }
        const double blockMeanSq = sumSq / juce::jmax (1, numSamples);
        const double momentaryA = std::exp (-(double) numSamples / (0.4 * sampleRate));
        const double shortA = std::exp (-(double) numSamples / (3.0 * sampleRate));
        lufsMeanSq = blockMeanSq + momentaryA * (lufsMeanSq - blockMeanSq);
        shortTermMeanSq = blockMeanSq + shortA * (shortTermMeanSq - blockMeanSq);

        const float momentary = energyToLufs (lufsMeanSq);
        const float shortTerm = energyToLufs (shortTermMeanSq);
        momentaryLufs.store (momentary, std::memory_order_relaxed);
        shortTermLufs.store (shortTerm, std::memory_order_relaxed);

        loudnessGateEnergy += sumSq;
        loudnessGateSamples += numSamples;
        const auto gateWindow = (juce::int64) std::llround (0.4 * sampleRate);
        if (loudnessGateSamples >= juce::jmax<juce::int64> (1, gateWindow))
        {
            updateIntegratedLoudness (
                energyToLufs (loudnessGateEnergy / (double) loudnessGateSamples));
            loudnessGateEnergy = 0.0;
            loudnessGateSamples = 0;
        }

        shortTermSamplesSeen += numSamples;
        lraSamplesUntilSnapshot -= numSamples;
        if (shortTermSamplesSeen >= (juce::int64) std::llround (3.0 * sampleRate)
            && lraSamplesUntilSnapshot <= 0)
        {
            updateLoudnessRange (shortTerm);
            lraSamplesUntilSnapshot += juce::jmax<juce::int64> (
                1, (juce::int64) std::llround (sampleRate));
        }
    }

    void PlaybackEngine::renderCalibrationBurst (juce::AudioBuffer<float>& buffer)
    {
        // A 5 ms 1 kHz tone at a known position on the calibration counter
        // (bounded maths — audio-thread safe).
        if (! calibrating.load())
            return;

        const int numSamples = buffer.getNumSamples();
        const auto impulseAt = (juce::int64) getCalibrationImpulseSample();
        const auto burstLen  = (juce::int64) (calibrationBurstSeconds * sampleRate);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto idx = calCounter + i;
            if (idx >= impulseAt && idx < impulseAt + burstLen)
            {
                const float v = 0.8f * std::sin (
                    juce::MathConstants<float>::twoPi * 1000.0f
                    * (float) (idx - impulseAt) / (float) sampleRate);
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.addSample (ch, i, v);
            }
        }
        calCounter += numSamples;
    }

    void PlaybackEngine::renderPreview (juce::AudioBuffer<float>& buffer)
    {
        const auto* state = previewExchange.acquire();
        if (state == nullptr || state->sample == nullptr)
        {
            lastPreviewState = nullptr;
            return;
        }

        // A new PreviewState publication means a fresh audition (even when
        // re-auditioning the same cached LoadedSample pointer): restart.
        if (state != lastPreviewState)
        {
            lastPreviewState = state;
            previewPosition  = 0.0;
        }

        const auto srcLen = state->sample->getNumSamples();
        const double ratio = state->sample->sampleRate / sampleRate
                           * juce::jlimit (0.25, 4.0, state->speed);
        const float previewGain = previewGainA.load (std::memory_order_relaxed);
        state->sample->requestReadAhead ((juce::int64) previewPosition);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto idx = (juce::int64) previewPosition;
            if (idx >= srcLen - 1)
                break;   // played through — stays silent until the next start

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            {
                const int srcCh = juce::jmin (ch, state->sample->getNumChannels() - 1);
                const float s = readSinc (*state->sample, srcCh, previewPosition);
                buffer.addSample (ch, i, s * previewGain);
            }
            previewPosition += ratio;
        }
        noteDiskMiss (state->sample);
    }

    void PlaybackEngine::noteDiskMiss (
        const std::shared_ptr<const LoadedSample>& sample) noexcept
    {
        if (sample == nullptr)
            return;

        const int protection = sample->streamProtectionLevel();
        int observed = diskProtectionThisBlock.load (std::memory_order_relaxed);
        while (observed < protection
               && ! diskProtectionThisBlock.compare_exchange_weak (
                    observed, protection, std::memory_order_relaxed,
                    std::memory_order_relaxed)) {}

        if (sample->consumeStreamCacheMiss()
            && ! diskMissThisBlock.exchange (true, std::memory_order_relaxed))
            diskDropoutCount.fetch_add (1, std::memory_order_relaxed);
    }

    namespace
    {
        constexpr int kFollowKeep = -1;
        constexpr int kFollowStop = -2;

        juce::uint32 launcherFollowHash (int scene, juce::uint32 sequence) noexcept
        {
            juce::uint32 x = 0x9e3779b9u ^ ((juce::uint32) scene * 0x85ebca6bu)
                                           ^ (sequence * 0xc2b2ae35u);
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            return x ^ (x >> 16);
        }

        int resolveLauncherFollow (const std::vector<LauncherSlotVoice>& slots,
                                   const LauncherSlotVoice& current,
                                   juce::uint32 sequence) noexcept
        {
            if (current.followAction == LauncherFollowAction::none)
                return kFollowKeep;

            const auto roll = (double) launcherFollowHash (current.scene, sequence)
                            / 4294967296.0;
            if (roll >= juce::jlimit (0.0, 1.0, (double) current.followChance))
                return kFollowKeep;

            if (current.followAction == LauncherFollowAction::stop)
                return kFollowStop;

            if (current.followAction == LauncherFollowAction::target)
            {
                for (const auto& slot : slots)
                    if (slot.scene == current.followTarget)
                        return slot.scene;
                return kFollowKeep;
            }

            if (current.followAction == LauncherFollowAction::next)
            {
                int first = std::numeric_limits<int>::max();
                int next  = std::numeric_limits<int>::max();
                for (const auto& slot : slots)
                {
                    first = juce::jmin (first, slot.scene);
                    if (slot.scene > current.scene)
                        next = juce::jmin (next, slot.scene);
                }
                return next != std::numeric_limits<int>::max() ? next : first;
            }

            if (current.followAction == LauncherFollowAction::previous)
            {
                int last = -1, previous = -1;
                for (const auto& slot : slots)
                {
                    last = juce::jmax (last, slot.scene);
                    if (slot.scene < current.scene)
                        previous = juce::jmax (previous, slot.scene);
                }
                return previous >= 0 ? previous : last;
            }

            int candidates = 0;
            for (const auto& slot : slots)
                if (slot.scene != current.scene)
                    ++candidates;
            if (candidates == 0)
                return kFollowKeep;

            int chosen = (int) (launcherFollowHash (current.scene, sequence + 0x51f15e5du)
                                % (juce::uint32) candidates);
            for (const auto& slot : slots)
                if (slot.scene != current.scene && chosen-- == 0)
                    return slot.scene;
            return kFollowKeep;
        }
    }

    // ── Clip launcher voice ─────────────────────────────────────────────────────
    // Per track: consume launch/stop requests, fire them exactly on the next bar
    // boundary, and render the playing slot as a looping voice. Audio slots read
    // through the shared windowed-sinc (with a 3 ms micro-fade around the loop
    // wrap so imperfect loop points never click); MIDI slots fire their notes
    // per loop cycle into the built-in synth or the plugin-instrument stream.
    void PlaybackEngine::renderLauncherTrack (int t, const LauncherState* ls,
                                              const EngineState* engineState,
                                              juce::AudioBuffer<float>& view, int numSamples,
                                              juce::int64 basePos, bool useBuiltinSynth,
                                              bool feedMidiBuffer, juce::MidiBuffer& midi)
    {
        auto& playingScene = lPlaying[(size_t) t];
        auto& queued  = lQueued[(size_t) t];
        auto& pos     = lPosSamples[(size_t) t];
        auto& cursor  = lNoteCursor[(size_t) t];
        auto& ccCursor = lCcCursor[(size_t) t];
        auto& repetition = lLoopRepetition[(size_t) t];
        auto& followLoopCount = lFollowLoopCount[(size_t) t];
        auto& followSequence = lFollowSequence[(size_t) t];
        auto& previousFired = lPreviousFired[(size_t) t];
        auto& conditionGroup = lConditionGroup[(size_t) t];
        auto& conditionGroupFired = lConditionGroupFired[(size_t) t];
        auto& conditionPass = lConditionPass[(size_t) t];

        auto releaseTrackNotesAt = [&] (int atSample)
        {
            const int clampedAt = juce::jlimit (0, juce::jmax (0, numSamples - 1), atSample);
            if (useBuiltinSynth)
                synths[(size_t) t].allNotesOff();
            if (feedMidiBuffer)
            {
                for (auto& o : pendingOffs[(size_t) t])
                    if (o.note >= 0)
                    {
                        midi.addEvent (juce::MidiMessage::noteOff (o.channel, o.note), clampedAt);
                        o.note = -1;
                    }
            }
            else
            {
                for (auto& o : pendingOffs[(size_t) t])
                    o.note = -1;
            }
        };

        // Pull any new request (exchange: consumed exactly once).
        if (const int req = lReq[(size_t) t].exchange (kLNone); req != kLNone)
            queued = req;

        // Resolve the playing/queued slots in the snapshot.
        auto slotFor = [&] (int scene) -> const LauncherSlotVoice*
        {
            if (ls == nullptr || scene < 0 || t >= (int) ls->tracks.size())
                return nullptr;
            for (const auto& s : ls->tracks[(size_t) t])
                if (s.scene == scene)
                    return &s;
            return nullptr;
        };

        const LauncherSlotVoice* cur = slotFor (playingScene);
        if (playingScene != kLNone && cur == nullptr)
        {
            releaseTrackNotesAt (0);
            playingScene = kLNone;   // slot vanished from the model — stop cleanly
        }

        // Quantum boundary inside this block? Launches/stops fire exactly there.
        // Quantum: bar (default) / beat / instant.
        const int    quantum = launchQuantum.load();
        int fireAt = -1;
        if (quantum == 2)
        {
            fireAt = 0;   // instant: fire at the top of this block
        }
        else if (engineState != nullptr)
        {
            const double blockSec = (double) basePos / sampleRate;
            const double blockQuarter = engineState->tempoMap.toQuarters (blockSec);
            const double boundaryQuarter = quantum == 0
                ? engineState->timeSignatureMap.nextBarAtOrAfter (blockQuarter)
                : engineState->timeSignatureMap.nextBeatAtOrAfter (blockQuarter);
            const juce::int64 boundarySample = (juce::int64) std::llround (
                engineState->tempoMap.toSeconds (boundaryQuarter) * sampleRate);
            if (boundarySample >= basePos && boundarySample < basePos + numSamples)
                fireAt = (int) (boundarySample - basePos);
        }
        else
        {
            const double tempo   = juce::jmax (1.0, bpm.load());
            const int    num     = juce::jmax (1, tsNum.load());
            const int    den     = tsDen.load() < 1 ? 4 : tsDen.load();
            const double beatSec = (60.0 / tempo) * 4.0 / (double) den;
            const double qSec    = quantum == 0 ? beatSec * (double) num : beatSec;
            const juce::int64 qSamples = juce::jmax ((juce::int64) 1,
                                                     (juce::int64) (qSec * sampleRate));
            const juce::int64 next = ((basePos + qSamples - 1) / qSamples) * qSamples;
            if (next >= basePos && next < basePos + numSamples)
                fireAt = (int) (next - basePos);
        }

        int begin = 0;   // where in this block the voice starts rendering
        if (queued != kLNone && fireAt >= 0)
        {
            // Release any held timeline or previous-scene notes at the exact
            // transition sample BEFORE emitting the newly launched clip's notes.
            releaseTrackNotesAt (fireAt);
            playingScene = (queued == kLStop) ? kLNone : queued;
            queued  = kLNone;
            pos     = 0.0;
            cursor  = 0;
            ccCursor = 0;
            repetition = 0;
            followLoopCount = 0;
            followSequence = 0;
            previousFired = false;
            conditionGroup = -1;
            conditionGroupFired = false;
            conditionPass = -1;
            cur     = slotFor (playingScene);
            begin   = fireAt;   // a fresh launch starts exactly on the bar
        }

        // UI mirrors (relaxed: a torn frame is harmless for indicators).
        lPlayingA[(size_t) t].store (playingScene);
        lQueuedA[(size_t) t].store (queued == kLStop ? kLNone : queued);

        if (playingScene == kLNone || cur == nullptr || cur->loopSeconds <= 0.0)
        {
            lPosA[(size_t) t].store (0.0f);
            return;
        }

        auto loopWrapped = [&] (int atSample) -> bool
        {
            cursor = 0;
            ccCursor = 0;
            repetition = repetition == std::numeric_limits<int>::max() ? repetition
                                                                        : repetition + 1;
            previousFired = false;
            conditionGroup = -1;
            conditionGroupFired = false;
            conditionPass = -1;

            if (cur->followAction == LauncherFollowAction::none)
                return true;

            followLoopCount = juce::jmin (followLoopCount + 1, 64);
            if (followLoopCount < juce::jlimit (1, 64, cur->followLoops))
                return true;

            followLoopCount = 0;
            const auto* trackSlots = ls != nullptr && t < (int) ls->tracks.size()
                                   ? &ls->tracks[(size_t) t] : nullptr;
            if (trackSlots == nullptr)
                return true;

            const int decision = resolveLauncherFollow (*trackSlots, *cur, followSequence++);
            if (decision == kFollowStop)
            {
                releaseTrackNotesAt (atSample);
                if (cur->sample != nullptr)
                    noteDiskMiss (cur->sample);
                playingScene = kLNone;
                cur = nullptr;
                return false;
            }
            if (decision >= 0)
            {
                releaseTrackNotesAt (atSample);
                if (cur->sample != nullptr)
                    noteDiskMiss (cur->sample);
                playingScene = decision;
                cur = slotFor (playingScene);
                pos = 0.0;
                cursor = 0;
                ccCursor = 0;
                repetition = 0;
                followLoopCount = 0;
                previousFired = false;
                conditionGroup = -1;
                conditionGroupFired = false;
                conditionPass = -1;
                return cur != nullptr && cur->loopSeconds > 0.0;
            }
            return true;
        };

        double loopSamples = cur->loopSeconds * sampleRate;
        double fadeSamples = juce::jmin (0.003 * sampleRate, loopSamples * 0.25);

        if (cur->sample != nullptr)
        {
            // Audio slot: loop the source window [offset, offset+loop) with a
            // wrap micro-fade; windowed-sinc read (same quality as clips).
            cur->sample->requestReadAhead (
                (juce::int64) ((cur->offsetSeconds + pos / sampleRate)
                               * cur->sample->sampleRate));
            if (cur->loopSeconds - pos / sampleRate < 1.0)
                cur->sample->requestReadAhead (
                    (juce::int64) (cur->offsetSeconds * cur->sample->sampleRate));

            for (int i = begin; i < numSamples; ++i)
            {
                const double srcRate = cur->sample->sampleRate;
                const auto srcLen = cur->sample->getNumSamples();
                const double cyc = pos / loopSamples;                      // 0..1
                float env = 1.0f;
                if (pos < fadeSamples)
                    env = (float) (pos / fadeSamples);                     // wrap fade-in
                else if (pos > loopSamples - fadeSamples)
                    env = (float) ((loopSamples - pos) / fadeSamples);     // wrap fade-out

                const double srcPos = (cur->offsetSeconds + pos / sampleRate) * srcRate;
                if (srcPos >= 0.0 && srcPos < (double) srcLen)
                    for (int ch = 0; ch < view.getNumChannels(); ++ch)
                    {
                        const int srcCh = juce::jmin (ch, cur->sample->getNumChannels() - 1);
                        const float s = readSinc (*cur->sample, srcCh, srcPos);
                        view.addSample (ch, i, s * cur->gain * env);
                    }

                pos += 1.0;
                if (pos >= loopSamples)
                {
                    pos = 0.0;
                    if (! loopWrapped (i))
                        break;
                    loopSamples = cur->loopSeconds * sampleRate;
                    fadeSamples = juce::jmin (0.003 * sampleRate, loopSamples * 0.25);
                    if (cur->sample == nullptr)
                        break;
                    cur->sample->requestReadAhead ((juce::int64) std::floor (
                        cur->offsetSeconds * cur->sample->sampleRate));
                }
                juce::ignoreUnused (cyc);
            }
            if (cur != nullptr && cur->sample != nullptr)
                noteDiskMiss (cur->sample);
        }
        else
        {
            // MIDI slot: fire notes as the loop position crosses them; the
            // cursor resets on wrap so every cycle replays the phrase.
            for (int i = begin; i < numSamples; ++i)
            {
                const double posSec = pos / sampleRate;
                while (ccCursor < (int) cur->ccEvents.size()
                       && cur->ccEvents[(size_t) ccCursor].timeSeconds <= posSec)
                {
                    const auto& event = cur->ccEvents[(size_t) ccCursor];
                    if (feedMidiBuffer)  midi.addEvent (event.msg, i);
                    if (useBuiltinSynth) synths[(size_t) t].handleController (event.msg);
                    ++ccCursor;
                }
                while (cursor < (int) cur->notes.size()
                       && cur->notes[(size_t) cursor].startSeconds <= posSec)
                {
                    const auto& n = cur->notes[(size_t) cursor];
                    const int notePass = repetition
                        * juce::jmax (1, cur->conditionPassesPerLoop)
                        + juce::jmax (0, n.conditionPassOffset);
                    if (conditionPass != notePass)
                    {
                        conditionPass = notePass;
                        conditionGroup = -1;
                        conditionGroupFired = false;
                        previousFired = false;
                    }

                    bool fired = false;
                    if (n.conditionGroup >= 0 && conditionGroup == n.conditionGroup)
                    {
                        // Every ratchet subdivision belongs to one authored note:
                        // probability/conditions are decided once, then the full
                        // retrigger burst either plays or stays silent together.
                        fired = conditionGroupFired;
                    }
                    else
                    {
                        const bool conditionPassed = music::conditionAllows (
                            n.condition, n.conditionCycle, notePass,
                            engineState != nullptr && engineState->fillMode, previousFired);
                        fired = conditionPassed && music::noteFires (
                            music::kProbabilitySeed, n.sourceIndex, notePass, n.probability);
                        previousFired = fired;
                        conditionGroup = n.conditionGroup;
                        conditionGroupFired = fired;
                    }
                    if (fired)
                    {
                        if (feedMidiBuffer)
                        {
                            releasePendingNoteIfActive (t, n.note, n.channel, i, midi);
                            midi.addEvent (juce::MidiMessage::noteOn (n.channel, n.note, n.velocity), i);
                            schedulePendingOff (t, n.note, n.channel,
                                i + (juce::int64) (n.lengthSeconds * sampleRate), i, midi);
                        }
                        if (useBuiltinSynth)
                        {
                            synths[(size_t) t].noteOn (n.note, n.velocity,
                                (juce::int64) (n.lengthSeconds * sampleRate), i, n.channel);
                        }
                    }
                    ++cursor;
                }

                pos += 1.0;
                if (pos >= loopSamples)
                {
                    pos = 0.0;
                    if (! loopWrapped (i))
                        break;
                    loopSamples = cur->loopSeconds * sampleRate;
                    if (cur->sample != nullptr)
                        break;
                }
            }
        }

        lPlayingA[(size_t) t].store (playingScene);
        lPosA[(size_t) t].store (playingScene == kLNone || loopSamples <= 0.0
                                   ? 0.0f : (float) (pos / loopSamples));
    }

    void PlaybackEngine::renderClip (const ClipVoice& clip,
                                     juce::AudioBuffer<float>& out,
                                     double blockStartSec)
    {
        if (clip.sample == nullptr)
            return;   // file was missing — clip is silent, not fatal

        const int numSamples = out.getNumSamples();
        const double clipEndSec  = clip.startSeconds + clip.lengthSeconds;
        const double blockEndSec = blockStartSec + numSamples / sampleRate;

        if (clipEndSec <= blockStartSec || clip.startSeconds >= blockEndSec)
            return;

        const int first = juce::jmax (0,
            (int) std::ceil ((clip.startSeconds - blockStartSec) * sampleRate));
        const int last  = juce::jmin (numSamples,
            (int) std::ceil ((clipEndSec - blockStartSec) * sampleRate));

        // The Source stays at its native rate and is read at the device rate.
        // When no conversion is needed (same rate, normal speed) every read
        // lands at the same sub-sample offset, so interpolating would only act
        // as a fixed low-pass on the whole clip (several dB down at the top of
        // the band). Read whole samples instead - a shift of under half a
        // sample - and keep windowed-sinc interpolation for real rate changes.
        const double srcRate = clip.sample->sampleRate;
        const bool wholeSamples = clip.speed == 1.0 && std::abs (srcRate - sampleRate) < 1.0e-6;
        const auto srcLen = clip.sample->getNumSamples();
        const double firstPosInClip = juce::jmax (
            0.0, blockStartSec + (double) first / sampleRate - clip.startSeconds);
        double firstReadPos = firstPosInClip;
        if (clip.loopSeconds > 0.0)
            firstReadPos -= std::floor (firstReadPos / clip.loopSeconds) * clip.loopSeconds;
        clip.sample->requestReadAhead ((juce::int64)
            ((clip.offsetSeconds + firstReadPos * clip.speed) * srcRate));
        if (clip.loopSeconds > 0.0 && clip.loopSeconds - firstReadPos < 1.0)
            clip.sample->requestReadAhead (
                (juce::int64) (clip.offsetSeconds * srcRate));

        for (int i = first; i < last; ++i)
        {
            const double songSec   = blockStartSec + (double) i / sampleRate;
            const double posInClip = songSec - clip.startSeconds;

            // Content loop: fold the READ position back into the first
            // loopSeconds, so a short source fills a long clip by repeating.
            // Only the read position folds - the fade envelope below still uses
            // the un-folded position, or the fade-out would fire at the end of
            // every repetition instead of at the end of the clip. Pure
            // arithmetic: no allocation, nothing unbounded.
            double readPos = posInClip;
            if (clip.loopSeconds > 0.0)
                readPos -= std::floor (readPos / clip.loopSeconds) * clip.loopSeconds;

            // Tempo follow (repitch): consume the source at `speed`, so the clip's
            // audio fills its (re-timed) span. speed==1 is the natural rate.
            const double srcPos    = (clip.offsetSeconds + readPos * clip.speed) * srcRate;

            const int idx = wholeSamples ? (int) std::llround (srcPos) : (int) srcPos;
            if (idx < 0 || idx >= srcLen)
                continue;   // clip extends past the audio — silence there

            // Fade envelope in the clip's chosen curve (default equal-power, so
            // crossfades stay at roughly constant loudness).
            float env = 1.0f;
            if (clip.fadeInSeconds > 0.0 && posInClip < clip.fadeInSeconds)
                env *= dsp::fadeGain ((float) (posInClip / clip.fadeInSeconds), clip.fadeCurve);

            const double tailStart = clip.lengthSeconds - clip.fadeOutSeconds;
            if (clip.fadeOutSeconds > 0.0 && posInClip > tailStart)
                env *= dsp::fadeGain ((float) (1.0 - (posInClip - tailStart) / clip.fadeOutSeconds),
                                      clip.fadeCurve);

            const float clipGain = clip.gainAuto.empty()
                ? clip.gain
                : juce::Decibels::decibelsToGain (
                    automation::evaluate (clip.gainAuto, posInClip));
            float clipLeft = 1.0f, clipRight = 1.0f;
            if (! clip.panAuto.empty())
                SendTap::balanceGains (
                    juce::jlimit (-1.0f, 1.0f,
                                  automation::evaluate (clip.panAuto, posInClip)),
                    clipLeft, clipRight);

            for (int ch = 0; ch < out.getNumChannels(); ++ch)
            {
                // Mono sources feed both sides; extra channels are dropped.
                const int srcCh = juce::jmin (ch, clip.sample->getNumChannels() - 1);
                // Whole samples when no conversion is needed (see above);
                // windowed-sinc interpolation for sample-rate / speed changes.
                const float s = wholeSamples ? readWhole (*clip.sample, srcCh, idx)
                                             : readSinc (*clip.sample, srcCh, srcPos);
                const float balance = ch == 0 ? clipLeft : ch == 1 ? clipRight : 1.0f;
                out.addSample (ch, i, s * clipGain * balance * env);
            }
        }
        noteDiskMiss (clip.sample);
    }
}
