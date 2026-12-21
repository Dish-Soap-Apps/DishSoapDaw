#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include "OfflineRender.h"

namespace dishsoap
{
    // What the export options dialog collects; consumed by the export flows.
    struct ExportParams
    {
        bool useLoopRegion = false;               // render just the loop region
        bool useSelection  = false;               // render just the selected clips' span
        int  bitDepth  = 24;                      // 16, 24, or (WAV only) 32 (float)
        bool flac      = false;
        bool ogg       = false;                   // lossy delivery (Vorbis)
        bool aiff      = false;                   // uncompressed AIFF (16/24-bit)
        bool mp3       = false;                   // optional MP3 via system lame/ffmpeg
        int  mp3Kbps   = 320;                     // 192 or 320 kbps
        int  oggQuality = 8;                      // JUCE quality index, ~256 kbps
        // 16-bit only; harmless elsewhere. 0 off / 1 flat TPDF / 2 noise-shaped.
        int  dither    = 1;
        bool normalize = false;                   // legacy bool: true -> -1 dBTP normalize
        NormalizeMode normalizeMode = NormalizeMode::off;
        double targetLufs = -14.0;                // BS.1770 target when normalizeMode == lufs
        double truePeakCeilingDb = -1.0;          // peak ceiling for both truePeak and lufs modes
        TailMode tail  = TailMode::autoDetect;    // let decays ring out by default
        double outRate = 0.0;                     // 0 = the device rate (no conversion)
        // A second file written from the SAME render, beside the first: 0 none,
        // 1 Ogg, 2 FLAC, 3 WAV 16-bit, 4 MP3 320 kbps. Rendering is the expensive
        // half of an export, so a lossless master plus a sendable copy should cost
        // one render, not two - which is the version of "batch export" a person
        // working alone actually wants.
        int companion = 0;
        // Final-mix delivery tags. Stem tasks intentionally leave this empty:
        // one recording-level ISRC must not be stamped onto every component.
        DeliveryMetadata metadata;
        // Stem-only choices. 0 = source tracks, 1 = buses/returns, 2 = both.
        int stemGroup = 0;
        // Tokens: {project}, {track}, {index}, {kind}.
        juce::String stemNameTemplate { "{index} {track}" };

        NormalizeMode effectiveNormalizeMode() const noexcept
        {
            return normalizeMode != NormalizeMode::off
                ? normalizeMode
                : (normalize ? NormalizeMode::truePeak : NormalizeMode::off);
        }
    };

    inline const char* exportFileExtension (const ExportParams& params) noexcept
    {
        if (params.mp3)  return ".mp3";
        if (params.ogg)  return ".ogg";
        if (params.flac) return ".flac";
        if (params.aiff) return ".aiff";
        return ".wav";
    }

    inline const char* exportFileFilter (const ExportParams& params) noexcept
    {
        if (params.mp3)  return "*.mp3";
        if (params.ogg)  return "*.ogg";
        if (params.flac) return "*.flac";
        if (params.aiff) return "*.aiff";
        return "*.wav";
    }

    inline juce::String exportFormatLabel (const ExportParams& params)
    {
        if (params.mp3)  return "MP3 (" + juce::String (params.mp3Kbps) + " kbps)";
        if (params.ogg)  return "Ogg Vorbis";
        if (params.flac) return juce::String (params.bitDepth == 16 ? 16 : 24) + "-bit FLAC";
        if (params.aiff) return juce::String (params.bitDepth == 16 ? 16 : 24) + "-bit AIFF";
        if (params.bitDepth == 32) return "32-bit float WAV";
        return juce::String (params.bitDepth == 16 ? 16 : 24) + "-bit WAV";
    }

    inline bool writeExportBuffer (const juce::AudioBuffer<float>& buffer, double rate,
                                   const juce::File& file, const ExportParams& params)
    {
        if (params.mp3)  return writeMp3  (buffer, rate, file, params.mp3Kbps, params.metadata);
        if (params.ogg)  return writeOgg  (buffer, rate, file, params.oggQuality, params.metadata);
        if (params.flac) return writeFlac (buffer, rate, file, params.bitDepth, params.metadata, params.dither);
        if (params.aiff) return writeAiff (buffer, rate, file, params.bitDepth, params.dither, params.metadata);
        return writeWav (buffer, rate, file, params.bitDepth, params.dither, params.metadata);
    }

    inline bool writeCompanionBuffer (const juce::AudioBuffer<float>& buffer, double rate,
                                      const juce::File& file, int companion, int dither,
                                      const DeliveryMetadata& metadata)
    {
        switch (companion)
        {
            case 1:  return writeOgg  (buffer, rate, file, 6, metadata);
            case 2:  return writeFlac (buffer, rate, file, 24, metadata, dither);
            case 3:  return writeWav  (buffer, rate, file, 16, dither, metadata);
            case 4:  return writeMp3  (buffer, rate, file, 320, metadata);
            default: return false;
        }
    }

    inline juce::String formatStemName (juce::String pattern,
                                        const juce::String& project,
                                        const juce::String& track,
                                        const juce::String& kind,
                                        int ordinal)
    {
        if (pattern.trim().isEmpty())
            pattern = "{index} {track}";
        pattern = pattern.replace ("{project}", project)
                         .replace ("{track}", track)
                         .replace ("{kind}", kind)
                         .replace ("{index}", juce::String (juce::jmax (1, ordinal)).paddedLeft ('0', 2));
        auto legal = juce::File::createLegalFileName (pattern.trim());
        return legal.isNotEmpty() ? legal : juce::String ("Stem ")
                                             + juce::String (juce::jmax (1, ordinal));
    }

    // Where the companion file goes. Same folder, same stem; a different
    // extension where that is enough to tell them apart, and a suffix where it
    // is not (a 16-bit WAV beside a 24-bit WAV would otherwise overwrite it).
    inline juce::File companionFileFor (const juce::File& main, int companion)
    {
        juce::File candidate;
        switch (companion)
        {
            case 1:  candidate = main.withFileExtension (".ogg"); break;
            case 2:  candidate = main.withFileExtension (".flac"); break;
            case 3:  candidate = main.getSiblingFile (main.getFileNameWithoutExtension()
                                                     + " (16-bit).wav"); break;
            case 4:  candidate = main.withFileExtension (".mp3"); break;
            default: return {};
        }
        if (candidate.getFullPathName().equalsIgnoreCase (main.getFullPathName()))
            candidate = main.getSiblingFile (main.getFileNameWithoutExtension()
                                             + " (companion)" + candidate.getFileExtension());
        return candidate;
    }

    // Renders the whole project offline by driving the live engine's process()
    // in a loop on a background thread, behind a progress bar, then writes a
    // WAV. The caller silences the live audio callback first (an `exporting`
    // flag), so the engine is only ever touched by THIS thread during the
    // bounce — no realtime/offline race. Same render path as playback, so the
    // export sounds exactly like what you hear.
    class MixExportJob : public juce::ThreadWithProgressWindow
    {
    public:
        MixExportJob (PlaybackEngine& eng, double rate, int block,
                      double lengthSeconds, juce::File file, bool normalize, int bits = 24,
                      bool asFlac = false,
                      double startSeconds = 0.0, TailMode tailMode = TailMode::fixedThree,
                      double targetRate = 0.0, bool asOgg = false, int oggQ = 8,
                      int useDither = 1, int companionFormat = 0,
                      DeliveryMetadata deliveryMetadata = {},
                      bool asAiff = false, bool asMp3 = false, int mp3Rate = 320,
                      NormalizeMode normMode = NormalizeMode::off,
                      double lufsTarget = -14.0, double ceilingDb = -1.0)
            : ThreadWithProgressWindow (juce::String::fromUTF8 ("Exporting mix…"), true, true),
              engine (eng), sampleRate (rate), blockSize (block),
              length (lengthSeconds), outFile (std::move (file)),
              start (startSeconds)
        {
            params.normalize = normalize;
            params.normalizeMode = normMode;
            params.targetLufs = lufsTarget;
            params.truePeakCeilingDb = ceilingDb;
            params.bitDepth = bits;
            params.flac = asFlac;
            params.ogg = asOgg;
            params.aiff = asAiff;
            params.mp3 = asMp3;
            params.mp3Kbps = mp3Rate;
            params.oggQuality = oggQ;
            params.dither = useDither;
            params.tail = tailMode;
            params.outRate = targetRate;
            params.companion = companionFormat;
            params.metadata = std::move (deliveryMetadata);
        }

        MixExportJob (PlaybackEngine& eng, double rate, int block,
                      double lengthSeconds, juce::File file,
                      const ExportParams& exportParams, double startSeconds = 0.0)
            : ThreadWithProgressWindow (juce::String::fromUTF8 ("Exporting mix…"), true, true),
              engine (eng), sampleRate (rate), blockSize (block),
              length (lengthSeconds), outFile (std::move (file)),
              start (startSeconds), params (exportParams)
        {}

        void run() override
        {
            // Give any audio block already in flight time to see the silence
            // flag the caller set, so we don't fight it for the engine.
            juce::Thread::sleep (100);

            auto mix = renderProject (engine, sampleRate, blockSize, length,
                params.normalize,
                [this] (double p) { setProgress (p); return ! threadShouldExit(); },
                start, params.tail, &tailLimited,
                params.effectiveNormalizeMode(), params.targetLufs, params.truePeakCeilingDb);

            if (threadShouldExit()) { cancelled = true; return; }
            if (engine.didOfflineRenderFail()) { failed = true; return; }

            truePeak = truePeakDb (mix);   // report so the user can spot clipping
            integratedLufs = integratedLoudnessDb (mix, sampleRate);

            // Convert AFTER measuring true peak & loudness: the levels the user
            // sees should be the mix's, not an artefact of the conversion.
            const double writeRate = params.outRate > 0.0 ? params.outRate : sampleRate;
            if (std::abs (writeRate - sampleRate) > 0.5)
                mix = resampleBuffer (mix, sampleRate, writeRate);

            if (! writeExportBuffer (mix, writeRate, outFile, params))
            {
                failed = true;
                return;
            }

            // Companion copy from the same buffer. A failure here does not fail
            // the export: the master is already on disk, and losing it because
            // the extra copy could not be written would be the wrong trade.
            if (params.companion > 0)
            {
                companionFile = companionFileFor (outFile, params.companion);
                if (! writeCompanionBuffer (mix, writeRate, companionFile,
                                            params.companion, params.dither, params.metadata))
                    companionFile = juce::File();
            }
        }

        bool wasCancelled() const { return cancelled; }
        bool didFail() const      { return failed; }
        juce::File getFile() const { return outFile; }
        juce::File getCompanionFile() const { return companionFile; }
        double getTruePeakDb() const { return truePeak; }
        double getIntegratedLufs() const { return integratedLufs; }
        // The automatic tail was still sounding at its 30 s limit.
        bool didTailReachLimit() const { return tailLimited; }

    private:
        PlaybackEngine& engine;
        double sampleRate;
        int    blockSize;
        double length;
        juce::File outFile;
        bool   tailLimited = false;
        double start = 0.0;
        ExportParams params;
        juce::File companionFile;
        double truePeak = -300.0;
        double integratedLufs = -std::numeric_limits<double>::infinity();
        bool   cancelled = false, failed = false;
    };

    struct RealtimeBouncePlan
    {
        juce::int64 contentSamples = 0;
        juce::int64 tailLimitSamples = 0;
        juce::int64 latencySkipSamples = 0;
    };

    inline RealtimeBouncePlan planRealtimeBounce (double contentSeconds,
                                                   double sampleRate,
                                                   TailMode tail,
                                                   double latencySeconds)
    {
        return {
            juce::jmax<juce::int64> (1, (juce::int64) std::llround (
                juce::jmax (0.0, contentSeconds) * sampleRate)),
            tail == TailMode::autoDetect ? (juce::int64) std::llround (30.0 * sampleRate)
          : tail == TailMode::fixedThree ? (juce::int64) std::llround (3.0 * sampleRate)
                                         : 0,
            juce::jmax<juce::int64> (0, (juce::int64) std::llround (
                juce::jmax (0.0, latencySeconds) * sampleRate))
        };
    }

    // Captures a selected hardware return while the normal device callback
    // plays the project in real time. The measured/driver round-trip latency is
    // discarded before writing, so sample zero in the file is the requested
    // range boundary rather than the interface's delayed response.
    class RealtimeBounceJob : public juce::ThreadWithProgressWindow
    {
    public:
        RealtimeBounceJob (PlaybackEngine& eng, double rate, int block,
                           double lengthSeconds, juce::File file,
                           int firstInputChannel, int inputChannels,
                           double startSeconds, TailMode tailMode,
                           int bits, double latencySeconds,
                           DeliveryMetadata deliveryMetadata = {})
            : ThreadWithProgressWindow ("Hardware bounce (real time)...", true, true),
              engine (eng), sampleRate (rate), blockSize (juce::jmax (block, 256)),
              length (lengthSeconds), outFile (std::move (file)),
              firstInput (juce::jmax (0, firstInputChannel)),
              channels (inputChannels == 1 ? 1 : 2), start (startSeconds),
              tail (tailMode), bitDepth (bits == 32 ? 32 : 24),
              latency (juce::jmax (0.0, latencySeconds)),
              metadata (std::move (deliveryMetadata))
        {}

        void run() override
        {
            ExportFileTransaction transaction (outFile);
            auto stream = transaction.createStream();
            if (stream == nullptr)
            {
                failed = true;
                return;
            }

            juce::WavAudioFormat wav;
            auto options = juce::AudioFormatWriterOptions()
                               .withSampleRate (sampleRate)
                               .withNumChannels (channels)
                               .withBitsPerSample (bitDepth);
            if (metadata.title.isNotEmpty())
                options = options.withMetadata (juce::WavAudioFormat::riffInfoTitle,
                                                metadata.title);
            if (metadata.artist.isNotEmpty())
                options = options.withMetadata (juce::WavAudioFormat::riffInfoArtist,
                                                metadata.artist);
            if (metadata.hasValidIsrc())
                options = options.withMetadata (
                    juce::WavAudioFormat::internationalStandardRecordingCode,
                    metadata.isrc);
            if (bitDepth == 32)
                options = options.withSampleFormat (
                    juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer = wav.createWriterFor (stream, options);
            if (writer == nullptr)
            {
                failed = true;
                return;
            }

            const auto plan = planRealtimeBounce (length, sampleRate, tail, latency);
            const auto maxWritten = plan.contentSamples + plan.tailLimitSamples;
            const auto quietNeeded = (juce::int64) std::llround (0.5 * sampleRate);
            const float silent = juce::Decibels::decibelsToGain (-66.0f);
            juce::int64 skip = plan.latencySkipSamples;
            juce::int64 written = 0;
            juce::int64 quiet = 0;
            bool tailFinished = false;

            juce::AudioBuffer<float> raw (
                PlaybackEngine::maxRecordInputChannels, juce::jmax (blockSize, 16384));
            juce::AudioBuffer<float> returned (channels, raw.getNumSamples());

            const bool loopWasOn = engine.getLoopOn();
            const double loopWasFrom = engine.getLoopStartSeconds();
            const double loopWasTo = engine.getLoopEndSeconds();
            const bool monoWas = engine.getMonitorMono();
            const bool dimWas = engine.getMonitorDim();
            const int soloWas = engine.getMonitorSolo();
            const bool referenceWas = engine.getMonitorReference();
            const float referenceDbWas = engine.getMonitorReferenceDb();
            const bool inputMonitorWas = engine.isMonitoring();
            const bool metronomeWas = engine.getMetronome();

            engine.setLoop (false, 0.0, 0.0);
            engine.setMonitorMono (false);
            engine.setMonitorDim (false);
            engine.setMonitorSolo (0);
            engine.setMonitorReference (false, referenceDbWas);
            engine.setMonitoring (false);   // never feed the return back to the send
            engine.setMetronome (false);    // clicks are a monitor aid, not program audio
            engine.stop();
            engine.seekSeconds (start);
            engine.startRealtimeBounceCapture();
            engine.play();

            auto restore = [&]
            {
                engine.stopRealtimeBounceCapture();
                engine.stop();
                engine.seekSeconds (0.0);
                engine.setLoop (loopWasOn, loopWasFrom, loopWasTo);
                engine.setMonitorMono (monoWas);
                engine.setMonitorDim (dimWas);
                engine.setMonitorSolo (soloWas);
                engine.setMonitorReference (referenceWas, referenceDbWas);
                engine.setMonitoring (inputMonitorWas);
                engine.setMetronome (metronomeWas);
            };

            double lastInputMs = juce::Time::getMillisecondCounterHiRes();
            while (! threadShouldExit() && written < maxWritten && ! tailFinished)
            {
                const int n = engine.popRecorded (raw);
                if (n <= 0)
                {
                    if (juce::Time::getMillisecondCounterHiRes() - lastInputMs > 3000.0)
                    {
                        failed = true;
                        break;
                    }
                    juce::Thread::sleep (2);
                    continue;
                }
                lastInputMs = juce::Time::getMillisecondCounterHiRes();

                int sourceStart = 0;
                if (skip > 0)
                {
                    const int discard = (int) juce::jmin ((juce::int64) n, skip);
                    sourceStart += discard;
                    skip -= discard;
                }
                int available = n - sourceStart;
                if (available <= 0)
                    continue;

                available = (int) juce::jmin ((juce::int64) available,
                                               maxWritten - written);
                int writeNow = available;
                for (int i = 0; i < available; ++i)
                {
                    float framePeak = 0.0f;
                    for (int ch = 0; ch < channels; ++ch)
                    {
                        const int input = firstInput + ch;
                        if (input < raw.getNumChannels())
                            framePeak = juce::jmax (
                                framePeak, std::abs (raw.getSample (input, sourceStart + i)));
                    }
                    peak = juce::jmax (peak, framePeak);
                    if (tail == TailMode::autoDetect
                        && written + i >= plan.contentSamples)
                    {
                        quiet = framePeak > silent ? 0 : quiet + 1;
                        if (quiet >= quietNeeded)
                        {
                            writeNow = i + 1;
                            tailFinished = true;
                            break;
                        }
                    }
                }

                for (int ch = 0; ch < channels; ++ch)
                {
                    const int input = firstInput + ch;
                    if (input < raw.getNumChannels())
                        returned.copyFrom (ch, 0, raw, input, sourceStart, writeNow);
                    else
                        returned.clear (ch, 0, writeNow);
                }
                if (! writer->writeFromAudioSampleBuffer (returned, 0, writeNow))
                {
                    failed = true;
                    break;
                }
                written += writeNow;
                setProgress ((double) written / (double) juce::jmax<juce::int64> (1, maxWritten));
                setStatusMessage ("Capturing return - "
                    + juce::String ((double) written / sampleRate, 1) + " s");
            }

            restore();
            writer.reset();
            stream.reset();
            cancelled = threadShouldExit();
            overflowed = engine.hadRecordOverflow();
            if (! cancelled && ! failed && ! overflowed)
            {
                failed = ! transaction.commit();
                setProgress (1.0);
            }
        }

        bool wasCancelled() const noexcept { return cancelled; }
        bool didFail() const noexcept { return failed; }
        bool didOverflow() const noexcept { return overflowed; }
        double getPeakDb() const noexcept
        {
            return juce::Decibels::gainToDecibels ((double) peak);
        }

    private:
        PlaybackEngine& engine;
        double sampleRate;
        int blockSize;
        double length;
        juce::File outFile;
        int firstInput;
        int channels;
        double start;
        TailMode tail;
        int bitDepth;
        double latency;
        DeliveryMetadata metadata;
        float peak = 0.0f;
        bool cancelled = false;
        bool failed = false;
        bool overflowed = false;
    };

    // Renders one WAV per track. Each stem needs a different engine snapshot
    // (only that track audible), and snapshots are rebuilt on the MESSAGE
    // thread — so the render thread asks for the rebuild via callAsync and
    // waits, then renders on its own thread (audio still silenced by caller).
    // Asks the message thread to republish the engine snapshot for one stem
    // (or the full mix, track = -1) and waits until it has. Rendering before
    // the new snapshot lands prints the PREVIOUS stem's audio into this file,
    // and a rebuild can be slow (it decodes the streamed clips in range), so
    // there is no short timeout: the wait ends when the rebuild runs, when the
    // user cancels, or after a long safety limit - and then the caller fails
    // the export instead of writing the wrong audio. If the request cannot be
    // posted at all (no message loop, or the app is quitting) it would never
    // run, so that fails at once. The event lives on the heap so a rebuild
    // finishing after we stop waiting signals valid memory.
    inline bool waitForExportRebuild (const std::function<void (int, bool)>& rebuild,
                                      int track, bool directTap,
                                      const std::function<bool()>& cancelled)
    {
        auto done = std::make_shared<juce::WaitableEvent>();
        if (! juce::MessageManager::callAsync ([fn = rebuild, track, directTap, done]
                                               {
                                                   fn (track, directTap);
                                                   done->signal();
                                               }))
            return false;
        constexpr int pollMs = 50, safetyLimitMs = 10 * 60 * 1000;
        for (int waited = 0; waited < safetyLimitMs; waited += pollMs)
        {
            if (done->wait (pollMs))
                return true;
            if (cancelled && cancelled())
                return false;
        }
        return false;
    }

    // Whether to leave a rendered stem out. Only a track without clips can be,
    // when it turned out to play nothing. A file already there is always
    // replaced: an older export's sound must not pass for this one's.
    inline bool leaveOutStem (bool onlyIfAudible, const juce::AudioBuffer<float>& audio,
                              const juce::File& destination)
    {
        if (! onlyIfAudible || destination.existsAsFile())
            return false;
        const float silence = juce::Decibels::decibelsToGain (-90.0f);
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            if (audio.getMagnitude (channel, 0, audio.getNumSamples()) >= silence)
                return false;
        return true;
    }

    class StemExportJob : public juce::ThreadWithProgressWindow
    {
    public:
        struct Stem
        {
            Stem (int index, juce::File destination, bool directTap = false,
                  juce::String stableTrackId = {}, bool keepOnlyIfAudible = false)
                : trackIndex (index), file (std::move (destination)),
                  directTrackTap (directTap), trackId (std::move (stableTrackId)),
                  onlyIfAudible (keepOnlyIfAudible)
            {}

            int trackIndex;
            juce::File file;
            bool directTrackTap = false;
            // Queued stems resolve this stable model id back to an index when
            // Run is pressed, so track reordering cannot bounce the wrong track.
            juce::String trackId;
            bool onlyIfAudible = false;   // see leaveOutStem
        };

        StemExportJob (PlaybackEngine& eng, double rate, int block, double lengthSeconds,
                       std::vector<Stem> stemsToRender,
                       std::function<void (int /*track, -1 = all*/, bool /*direct tap*/)> rebuildForSolo,
                       double startSeconds = 0.0, TailMode tailMode = TailMode::fixedThree,
                       int bits = 24, bool asFlac = false, double targetRate = 0.0,
                       bool asOgg = false, int oggQ = 8, int useDither = 1,
                       bool asAiff = false, bool asMp3 = false, int mp3Rate = 320)
            : ThreadWithProgressWindow (juce::String::fromUTF8 ("Exporting stems…"), true, true),
              engine (eng), sampleRate (rate), blockSize (block), length (lengthSeconds),
              stems (std::move (stemsToRender)), rebuild (std::move (rebuildForSolo)),
              start (startSeconds)
        {
            params.tail = tailMode;
            params.bitDepth = bits;
            params.flac = asFlac;
            params.outRate = targetRate;
            params.ogg = asOgg;
            params.oggQuality = oggQ;
            params.dither = useDither;
            params.aiff = asAiff;
            params.mp3 = asMp3;
            params.mp3Kbps = mp3Rate;
        }

        void run() override
        {
            juce::Thread::sleep (100);
            const int n = (int) stems.size();

            for (int i = 0; i < n && ! threadShouldExit(); ++i)
            {
                // Solo this stem's track + republish the snapshot on the
                // message thread, then wait for it before rendering.
                if (! requestRebuild (stems[(size_t) i].trackIndex,
                                      stems[(size_t) i].directTrackTap))
                {
                    if (! threadShouldExit()) failed = true;
                    break;
                }
                setStatusMessage ("Stem " + juce::String (i + 1) + " of " + juce::String (n));

                auto mix = renderProject (engine, sampleRate, blockSize, length, false,
                    [this, i, n] (double p) { setProgress ((i + p) / n); return ! threadShouldExit(); },
                    start, params.tail);

                if (threadShouldExit()) break;
                if (engine.didOfflineRenderFail()) { failed = true; break; }
                if (leaveOutStem (stems[(size_t) i].onlyIfAudible, mix, stems[(size_t) i].file))
                    continue;
                const double writeRate = params.outRate > 0.0 ? params.outRate : sampleRate;
                if (std::abs (writeRate - sampleRate) > 0.5)
                    mix = resampleBuffer (mix, sampleRate, writeRate);
                if (! writeExportBuffer (mix, writeRate, stems[(size_t) i].file, params))
                    failed = true;
                else
                    ++written;
            }

            requestRebuild (-1, false);   // restore the full mix
        }

        bool didFail() const { return failed; }
        int  getNumWritten() const { return written; }

    private:
        bool requestRebuild (int track, bool directTap)
        {
            return waitForExportRebuild (rebuild, track, directTap,
                                         [this] { return threadShouldExit(); });
        }

        PlaybackEngine& engine;
        double sampleRate;
        int    blockSize;
        double length;
        int    written = 0;
        std::vector<Stem> stems;
        std::function<void (int, bool)> rebuild;
        double start = 0.0;
        ExportParams params;
        bool failed = false;
    };

    enum class ExportQueueKind   { mix, stems };
    enum class ExportQueueStatus { pending, running, complete, failed };

    struct ExportQueueTask
    {
        juce::uint64 id = 0;
        ExportQueueKind kind = ExportQueueKind::mix;
        ExportQueueStatus status = ExportQueueStatus::pending;
        juce::String name;
        juce::File destination;
        ExportParams params;
        double startSeconds = 0.0;
        double contentSeconds = 0.0;
        std::vector<StemExportJob::Stem> stems;
        juce::String resultSummary;

        int renderPasses() const noexcept
        {
            return kind == ExportQueueKind::stems
                     ? juce::jmax (1, (int) stems.size()) : 1;
        }
    };

    struct ExportQueuePlan
    {
        int pendingJobs = 0;
        int renderPasses = 0;
        double sourceSeconds = 0.0;
    };

    struct ExportQueueRunSummary
    {
        bool started = false;
        bool cancelled = false;
        int completed = 0;
        int failed = 0;
        int recovered = 0;   // interrupted jobs safely returned to Pending
        juce::String message;
    };

    inline ExportQueuePlan planExportQueue (const std::vector<ExportQueueTask>& tasks)
    {
        ExportQueuePlan plan;
        for (const auto& task : tasks)
            if (task.status == ExportQueueStatus::pending)
            {
                ++plan.pendingJobs;
                plan.renderPasses += task.renderPasses();
                plan.sourceSeconds += task.contentSeconds * task.renderPasses();
            }
        return plan;
    }

    struct ExportQueueResult
    {
        juce::uint64 id = 0;
        bool completed = false;
        bool failed = false;
        double truePeakDb = -300.0;
        double integratedLufs = -std::numeric_limits<double>::infinity();
        int stemsWritten = 0;
        juce::File companionFile;
    };

    // Runs a heterogeneous batch behind one progress window. The MainComponent
    // freezes the live engine once for the whole batch; this worker swaps only
    // the stem-solo snapshot between passes, keeping every render serial and
    // deterministic while the message thread continues pumping the modal UI.
    class ExportQueueJob : public juce::ThreadWithProgressWindow
    {
    public:
        ExportQueueJob (PlaybackEngine& eng, double rate, int block,
                        std::vector<ExportQueueTask> tasksToRun,
                        std::function<void (int, bool)> rebuildForSolo)
            : ThreadWithProgressWindow ("Running export queue...", true, true),
              engine (eng), sampleRate (rate), blockSize (block),
              tasks (std::move (tasksToRun)), rebuild (std::move (rebuildForSolo))
        {}

        void run() override
        {
            juce::Thread::sleep (100);
            int totalPasses = 0;
            for (const auto& task : tasks)
                totalPasses += task.renderPasses();
            totalPasses = juce::jmax (1, totalPasses);

            int completedPasses = 0;
            for (size_t taskIndex = 0; taskIndex < tasks.size() && ! threadShouldExit(); ++taskIndex)
            {
                const auto& task = tasks[taskIndex];
                ExportQueueResult result;
                result.id = task.id;
                bool taskCompleted = false;
                setStatusMessage ("Job " + juce::String ((int) taskIndex + 1) + " of "
                                  + juce::String ((int) tasks.size()) + " - " + task.name);

                if (task.kind == ExportQueueKind::mix)
                {
                    if (! requestRebuild (-1, false))
                    {
                        if (threadShouldExit())
                            break;
                        result.failed = true;
                        result.completed = true;   // recorded as a failed job, like a render failure
                        results.push_back (result);
                        ++completedPasses;
                        continue;
                    }
                    auto mix = renderProject (engine, sampleRate, blockSize,
                        task.contentSeconds, task.params.normalize,
                        [this, completedPasses, totalPasses] (double p)
                        {
                            setProgress ((completedPasses + p) / totalPasses);
                            return ! threadShouldExit();
                        }, task.startSeconds, task.params.tail, nullptr,
                        task.params.effectiveNormalizeMode(),
                        task.params.targetLufs, task.params.truePeakCeilingDb);

                    if (threadShouldExit())
                        break;

                    if (engine.didOfflineRenderFail())
                    {
                        result.failed = true;
                        ++completedPasses;
                        taskCompleted = true;
                    }

                    if (! taskCompleted)
                    {
                        result.truePeakDb = truePeakDb (mix);
                        result.integratedLufs = integratedLoudnessDb (mix, sampleRate);
                        const double writeRate = task.params.outRate > 0.0
                                                   ? task.params.outRate : sampleRate;
                        if (std::abs (writeRate - sampleRate) > 0.5)
                            mix = resampleBuffer (mix, sampleRate, writeRate);

                        result.failed = ! writeBuffer (
                            mix, writeRate, task.destination, task.params);
                        if (! result.failed && task.params.companion > 0)
                        {
                            result.companionFile = companionFileFor (
                                task.destination, task.params.companion);
                            if (! writeCompanionBuffer (mix, writeRate, result.companionFile,
                                                        task.params.companion, task.params.dither,
                                                        task.params.metadata))
                                result.companionFile = juce::File();
                        }
                        ++completedPasses;
                        taskCompleted = true;
                    }
                }
                else
                {
                    const int stemCount = (int) task.stems.size();
                    int stemsCompleted = 0;
                    for (int stemIndex = 0;
                         stemIndex < stemCount && ! threadShouldExit(); ++stemIndex)
                    {
                        const auto& stem = task.stems[(size_t) stemIndex];
                        if (! requestRebuild (stem.trackIndex, stem.directTrackTap))
                        {
                            if (threadShouldExit())
                                break;
                            result.failed = true;
                            ++completedPasses;
                            break;
                        }
                        setStatusMessage ("Job " + juce::String ((int) taskIndex + 1) + " of "
                                          + juce::String ((int) tasks.size()) + " - " + task.name
                                          + " (stem " + juce::String (stemIndex + 1) + " of "
                                          + juce::String (stemCount) + ")");
                        auto mix = renderProject (engine, sampleRate, blockSize,
                            task.contentSeconds, false,
                            [this, completedPasses, totalPasses] (double p)
                            {
                                setProgress ((completedPasses + p) / totalPasses);
                                return ! threadShouldExit();
                            }, task.startSeconds, task.params.tail);
                        if (threadShouldExit())
                            break;
                        if (engine.didOfflineRenderFail())
                        {
                            result.failed = true;
                            ++completedPasses;
                            break;
                        }

                        if (! leaveOutStem (stem.onlyIfAudible, mix, stem.file))
                        {
                            const double writeRate = task.params.outRate > 0.0
                                                       ? task.params.outRate : sampleRate;
                            if (std::abs (writeRate - sampleRate) > 0.5)
                                mix = resampleBuffer (mix, sampleRate, writeRate);
                            if (writeBuffer (mix, writeRate, stem.file, task.params))
                                ++result.stemsWritten;
                            else
                                result.failed = true;
                        }
                        ++completedPasses;
                        ++stemsCompleted;
                    }
                    taskCompleted = stemsCompleted == stemCount || result.failed;
                }

                // A cancel pressed during a non-interruptible disk write must
                // not leave a fully written task labelled Pending. Partial
                // stem jobs remain retryable; fully written jobs are recorded.
                if (taskCompleted)
                {
                    result.completed = true;
                    results.push_back (result);
                    setProgress ((double) completedPasses / totalPasses);
                }
            }

            requestRebuild (-1, false);
            cancelled = threadShouldExit();
        }

        const std::vector<ExportQueueResult>& getResults() const noexcept { return results; }
        bool wasCancelled() const noexcept { return cancelled; }

    private:
        static bool writeBuffer (const juce::AudioBuffer<float>& buffer, double rate,
                                 const juce::File& file, const ExportParams& params)
        {
            return writeExportBuffer (buffer, rate, file, params);
        }

        bool requestRebuild (int track, bool directTap)
        {
            return waitForExportRebuild (rebuild, track, directTap,
                                         [this] { return threadShouldExit(); });
        }

        PlaybackEngine& engine;
        double sampleRate;
        int blockSize;
        std::vector<ExportQueueTask> tasks;
        std::function<void (int, bool)> rebuild;
        std::vector<ExportQueueResult> results;
        bool cancelled = false;
    };
}
