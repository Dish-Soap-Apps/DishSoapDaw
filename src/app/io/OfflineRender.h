#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <memory>
#include <cstring>
#include <cmath>
#include <limits>
#include <vector>
#include "../engine/PlaybackEngine.h"
#include "dsp/Resampler.h"
#include "dsp/SampleRateConversion.h"
#include "ExportFileTransaction.h"
#include "Loudness.h"
#include "TruePeak.h"

namespace dishsoap
{
    struct DeliveryMetadata
    {
        juce::String title;
        juce::String artist;
        juce::String isrc;

        bool isEmpty() const noexcept
        {
            return title.isEmpty() && artist.isEmpty() && isrc.isEmpty();
        }

        bool hasValidIsrc() const noexcept
        {
            if (isrc.length() != 12)
                return false;
            for (const auto character : isrc)
                if (! ((character >= 'A' && character <= 'Z')
                       || (character >= '0' && character <= '9')))
                    return false;
            return true;
        }
    };

    // truePeakDb() lives in TruePeak.h so analysis code can use it without the
    // engine headers.

    // GUI-free offline render helpers, shared by the export job and the tests.
    // The caller must have given this code exclusive use of the engine (the
    // live audio callback silenced), since renderProject drives process()
    // directly. Same path as playback → the bounce matches what you hear.

    // How the render treats the sound PAST the content's end (FX tails):
    //   none        — stop exactly at lengthSeconds (tests / raw bounces)
    //   fixedThree  — the classic flat +3 s pad
    //   autoDetect  — KEEP rendering until the master output actually falls
    //                 silent (below -66 dBFS for ~0.5 s), so long reverb/delay
    //                 decays ring out naturally; capped at +30 s.
    enum class TailMode { none, fixedThree, autoDetect };

    // Renders the engine state to a stereo buffer. `lengthSeconds` is the
    // CONTENT length; the tail is handled here per `tail`. `startSeconds`
    // renders a region (seek there first). The loop/cycle region is disabled
    // for the duration — otherwise the playhead would wrap mid-render — and
    // restored afterwards. `progress` is 0..1; return false to cancel.
    // `tailReachedLimit`, if given, is set when an automatic tail was still
    // sounding at its +30 s cap (something never falls silent).
    inline juce::AudioBuffer<float> renderProject (PlaybackEngine& engine, double sampleRate,
                                                   int blockSize, double lengthSeconds,
                                                   bool normalize,
                                                   const std::function<bool (double)>& progress = {},
                                                   double startSeconds = 0.0,
                                                   TailMode tail = TailMode::none,
                                                   bool* tailReachedLimit = nullptr,
                                                   NormalizeMode normalizeMode = NormalizeMode::off,
                                                   double targetLufs = -14.0,
                                                   double truePeakCeilingDb = -1.0)
    {
        if (tailReachedLimit != nullptr)
            *tailReachedLimit = false;
        const juce::int64 content = juce::jmax<juce::int64> (1, (juce::int64) (lengthSeconds * sampleRate));
        // The master output trails the timeline by the project's latency
        // compensation plus the master inserts' latency; a direct track tap
        // (bus/return stem, freeze, bounce-in-place) trails by its own tap
        // latency (upstream PDC + insert latency). Render that much further and
        // drop it from the front so every mix and stem starts sample-aligned on
        // the timeline and Tail = None ends where the content ends.
        const juce::int64 latency = engine.hasExportTrackTap()
            ? (juce::int64) juce::jmax (0, engine.getLastExportTrackTapLatencySamples())
            : (juce::int64) juce::jmax (0, engine.getMasterOutputLatencySamples());
        const juce::int64 total = content + latency;
        const juce::int64 tailCap =
            tail == TailMode::autoDetect ? (juce::int64) (30.0 * sampleRate)
          : tail == TailMode::fixedThree ? (juce::int64) (3.0  * sampleRate)
                                         : 0;
        juce::AudioBuffer<float> mix (2, (int) (total + tailCap));
        mix.clear();

        // The loop region would wrap the playhead mid-render — park it.
        const bool   loopWasOn   = engine.getLoopOn();
        const double loopWasFrom = engine.getLoopStartSeconds();
        const double loopWasTo   = engine.getLoopEndSeconds();
        engine.setLoop (false, 0.0, 0.0);

        // Park the monitor section too: MONO / DIM / L-R solo / REF are
        // listening checks, and a bounce must never come out mono or attenuated
        // because a monitor button happened to be lit.
        const bool monoWas = engine.getMonitorMono();
        const bool dimWas  = engine.getMonitorDim();
        const int  soloWas = engine.getMonitorSolo();
        const bool referenceWas = engine.getMonitorReference();
        const float referenceDbWas = engine.getMonitorReferenceDb();
        engine.setMonitorMono (false);
        engine.setMonitorDim (false);
        engine.setMonitorSolo (0);
        engine.setMonitorReference (false, referenceDbWas);

        engine.beginOfflineRender();
        engine.stop();
        engine.seekSeconds (startSeconds);
        engine.play();

        juce::AudioBuffer<float> scratch (2, blockSize);
        juce::int64 done = 0;
        bool cancelled = false;
        while (done < total)
        {
            const int n = (int) juce::jmin ((juce::int64) blockSize, total - done);
            juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), 2, 0, n);
            view.clear();
            engine.process (view);
            if (engine.didOfflineRenderFail())
                { cancelled = true; break; }
            for (int ch = 0; ch < 2; ++ch)
                mix.copyFrom (ch, (int) done, view, ch, 0, n);
            done += n;
            if (progress && ! progress ((double) done / (double) (total + tailCap)))
                { cancelled = true; break; }
        }

        // Tail: keep rolling past the content until silence (or the fixed pad).
        if (! cancelled && tailCap > 0)
        {
            // "Silent" is -80 dBFS: a reverb or delay still ringing at -66, the
            // old threshold, is audible on headphones when the file stops there.
            const float silentLin    = juce::Decibels::decibelsToGain (-80.0f);
            const juce::int64 needed = (juce::int64) (0.5  * sampleRate);   // this much quiet = done
            const juce::int64 keep   = (juce::int64) (0.25 * sampleRate);   // breathe past the last sound
            juce::int64 quiet = 0, lastAudible = 0, extra = 0;
            bool heardTail = false;

            while (extra < tailCap)
            {
                const int n = (int) juce::jmin ((juce::int64) blockSize, tailCap - extra);
                juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), 2, 0, n);
                view.clear();
                engine.process (view);
                if (engine.didOfflineRenderFail())
                    { cancelled = true; break; }
                for (int ch = 0; ch < 2; ++ch)
                    mix.copyFrom (ch, (int) (total + extra), view, ch, 0, n);
                extra += n;

                if (tail == TailMode::autoDetect)
                {
                    const float peak = juce::jmax (view.getMagnitude (0, 0, n),
                                                   view.getMagnitude (1, 0, n));
                    if (peak > silentLin)
                    {
                        quiet = 0;
                        lastAudible = extra;
                        heardTail = true;
                    }
                    else if ((quiet += n) >= needed)
                        break;   // the decay has genuinely finished
                }
                if (progress && ! progress ((double) (total + extra) / (double) (total + tailCap)))
                    { cancelled = true; break; }
            }

            if (tailReachedLimit != nullptr)
                *tailReachedLimit = tail == TailMode::autoDetect && ! cancelled
                                 && extra >= tailCap && quiet < needed;

            const juce::int64 tailLen = tail == TailMode::autoDetect
                ? (heardTail ? juce::jmin (tailCap, lastAudible + keep) : 0)
                : extra;
            mix.setSize (2, (int) (total + tailLen), true, true, true);   // trim the silence

            // The kept tail stops a moment after the last sound above the
            // threshold, with whatever is still decaying underneath it (or a
            // tail that was cut at the limit). Fade that last stretch so the
            // file ends at silence instead of on a step.
            if (tail == TailMode::autoDetect && tailLen > 0)
            {
                const int fade = (int) juce::jmin (keep, tailLen);
                mix.applyGainRamp (mix.getNumSamples() - fade, fade, 1.0f, 0.0f);
            }
        }
        else if (tailCap > 0)
        {
            mix.setSize (2, (int) juce::jmax<juce::int64> (1, done), true, true, true);
        }

        // Drop the latency lead-in (see above).
        if (latency > 0 && mix.getNumSamples() > latency)
        {
            const int keep = mix.getNumSamples() - (int) latency;
            for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                std::memmove (mix.getWritePointer (ch), mix.getReadPointer (ch, (int) latency),
                              (size_t) keep * sizeof (float));
            mix.setSize (2, keep, true, true, true);
        }

        engine.stop();
        engine.endOfflineRender();
        engine.seekSeconds (0.0);
        engine.setLoop (loopWasOn, loopWasFrom, loopWasTo);
        engine.setMonitorMono (monoWas);
        engine.setMonitorDim (dimWas);
        engine.setMonitorSolo (soloWas);
        engine.setMonitorReference (referenceWas, referenceDbWas);
        if (progress) progress (1.0);

        if (engine.didOfflineSourceFail()) return {};

        const auto effectiveNorm = normalizeMode != NormalizeMode::off
            ? normalizeMode
            : (normalize ? NormalizeMode::truePeak : NormalizeMode::off);
        if (effectiveNorm != NormalizeMode::off)
            applyDeliveryNormalization (mix, sampleRate, effectiveNorm, targetLufs, truePeakCeilingDb);
        return mix;
    }

    // ── Dither for 16-bit delivery ──────────────────────────────────────────
    // 0 = off, 1 = flat TPDF, 2 = noise-shaped TPDF.
    //
    // Flat TPDF (±1 LSB triangular) trades quantisation distortion for a benign
    // noise floor spread evenly across the spectrum. Noise shaping moves most of
    // that noise above ~10 kHz, where the ear is far less sensitive: the audible
    // floor drops further for the same bit depth. It is NOT automatically the
    // better choice — shaped noise is louder in total, so a file headed for more
    // processing (or another sample-rate conversion) should stay flat.
    //
    // Shaping has to quantise HERE rather than leaving it to the writer, because
    // the feedback loop needs the quantisation error. The result already sits on
    // the 16-bit grid, so the writer's own rounding is then a no-op.
    enum class Dither { off = 0, flat = 1, shaped = 2 };

    inline juce::AudioBuffer<float> applyDither (const juce::AudioBuffer<float>& buffer,
                                                 Dither mode)
    {
        if (mode == Dither::off)
            return buffer;

        juce::AudioBuffer<float> out (buffer.getNumChannels(), buffer.getNumSamples());
        juce::Random rng (0x515ED17);   // fixed seed, so exports are reproducible
        const float lsb = 1.0f / 32768.0f;

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const float* src = buffer.getReadPointer (ch);
            float*       dst = out.getWritePointer (ch);
            float e1 = 0.0f, e2 = 0.0f;   // the last two quantisation errors

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const float tpdf = (rng.nextFloat() - rng.nextFloat()) * lsb;   // triangular

                if (mode == Dither::flat)
                {
                    dst[i] = src[i] + tpdf;   // the writer does the quantising
                    continue;
                }

                // Subtracting the filtered error gives a noise transfer function
                // of (1 - z^-1)^2: a second-order high-pass on the error alone,
                // leaving the signal itself untouched.
                const float in = src[i] - (2.0f * e1 - e2);
                const float d  = in + tpdf;
                const float q  = std::round (d / lsb) * lsb;
                e2 = e1;
                e1 = q - d;
                dst[i] = q;
            }
        }
        return out;
    }

    // Write `buffer` through `fmt` at 16, 24, or (for WAV) 32-bit IEEE float,
    // dithering at 16-bit PCM per the mode above.
    inline bool writeWith (juce::AudioFormat& fmt, const juce::AudioBuffer<float>& buffer,
                           double sampleRate, const juce::File& file, int bitDepth,
                           int dither = 1, const DeliveryMetadata& metadata = {})
    {
        ExportFileTransaction transaction (file);
        auto stream = transaction.createStream();
        if (stream == nullptr)
            return false;

        const bool isWav = dynamic_cast<juce::WavAudioFormat*> (&fmt) != nullptr;
        const int effectiveBits = (bitDepth == 32 && isWav) ? 32
                                : (bitDepth == 16 ? 16 : 24);

        auto options = juce::AudioFormatWriterOptions()
                           .withSampleRate (sampleRate)
                           .withNumChannels (buffer.getNumChannels())
                           .withBitsPerSample (effectiveBits);
        if (effectiveBits == 32 && isWav)
            options = options.withSampleFormat (
                juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        if (isWav)
        {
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
        }

        auto writer = fmt.createWriterFor (stream, options);
        if (writer == nullptr)
            return false;

        bool wrote = false;
        if (effectiveBits == 16 && dither > 0)
        {
            auto d = applyDither (buffer, static_cast<Dither> (juce::jlimit (0, 2, dither)));
            wrote = writer->writeFromAudioSampleBuffer (d, 0, d.getNumSamples());
        }
        else
        {
            wrote = writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        }
        writer.reset(); // finalize the encoder before checking disk status
        stream.reset();
        return wrote && transaction.commit();
    }

    // Sample-rate conversion for export. The engine renders at the DEVICE rate
    // (it is the same code path as playback, which is what makes an export
    // sound like what you heard); converting afterwards is what lets the file
    // be 44.1 k while the interface runs at 48 k.
    //
    // Offline, centred Blackman-windowed sinc: cutoff and support follow the
    // LOWER Nyquist frequency. A fixed-cutoff streaming interpolator aliases
    // during downsampling and shifts/truncates the result by its causal delay.
    // Phase interpolation avoids a trigonometric calculation for every tap.
    inline juce::AudioBuffer<float> resampleBuffer (const juce::AudioBuffer<float>& src,
                                                    double fromRate, double toRate)
    {
        return dsp::convertSampleRate (src, fromRate, toRate);
    }

    inline bool writeWav (const juce::AudioBuffer<float>& buffer, double sampleRate,
                          const juce::File& file, int bitDepth, int dither = 1,
                          const DeliveryMetadata& metadata = {})
    {
        juce::WavAudioFormat wav;
        return writeWith (wav, buffer, sampleRate, file, bitDepth, dither, metadata);
    }

    // AIFF: uncompressed big-endian PCM (16- or 24-bit), widely requested in
    // Logic/Pro Tools and broadcast mastering workflows.
    inline bool writeAiff (const juce::AudioBuffer<float>& buffer, double sampleRate,
                           const juce::File& file, int bitDepth = 24, int dither = 1,
                           const DeliveryMetadata& metadata = {})
    {
        juce::AiffAudioFormat aiff;
        return writeWith (aiff, buffer, sampleRate, file, bitDepth == 16 ? 16 : 24, dither, metadata);
    }

    struct SystemMp3Encoder
    {
        juce::File executable;
        bool isLame = false;

        bool isValid() const noexcept { return executable.existsAsFile(); }
    };

    // Locates an optional system MP3 encoder (`lame` or `ffmpeg`) without
    // invoking a shell, keeping Dish Soap zero-dependency and license-clean.
    inline SystemMp3Encoder findSystemMp3Encoder()
    {
        juce::StringArray searchDirs;
        const auto envPath = juce::SystemStats::getEnvironmentVariable ("PATH", {});
       #if JUCE_WINDOWS
        searchDirs.addTokens (envPath, ";", "\"");
        const char* names[] { "lame.exe", "ffmpeg.exe" };
       #else
        searchDirs.addTokens (envPath, ":", "\"");
        searchDirs.addIfNotAlreadyThere ("/usr/bin");
        searchDirs.addIfNotAlreadyThere ("/usr/local/bin");
        searchDirs.addIfNotAlreadyThere ("/opt/homebrew/bin");
        const char* names[] { "lame", "ffmpeg" };
       #endif
        for (int n = 0; n < 2; ++n)
        {
            for (const auto& dir : searchDirs)
            {
                if (dir.trim().isEmpty())
                    continue;
                const auto candidate = juce::File (dir.trim()).getChildFile (names[n]);
                if (candidate.existsAsFile())
                    return { candidate, n == 0 };
            }
        }
        return {};
    }

    inline bool isMp3ExportAvailable()
    {
        return findSystemMp3Encoder().isValid();
    }

    // Writes an MP3 file by encoding a temporary 24-bit PCM WAV through the
    // discovered system `lame` or `ffmpeg` executable. Uses a direct argv array
    // (never a shell) and commits atomically via TemporaryFile.
    inline bool writeMp3 (const juce::AudioBuffer<float>& buffer, double sampleRate,
                          const juce::File& file, int kbps = 320,
                          const DeliveryMetadata& metadata = {})
    {
        const auto encoder = findSystemMp3Encoder();
        if (! encoder.isValid())
            return false;

        const int clampedKbps = juce::jlimit (64, 320, kbps);
        const auto tempWavFile = file.getParentDirectory().getNonexistentChildFile (
            ".dishsoap-mp3-src-" + juce::Uuid().toString(), ".wav", false);
        struct TempCleanup
        {
            juce::File f;
            ~TempCleanup() { if (f.existsAsFile()) f.deleteFile(); }
        } cleanup { tempWavFile };

        if (! writeWav (buffer, sampleRate, tempWavFile, 24, 0, {}))
            return false;

        juce::TemporaryFile temporary (file);
        const auto outPath = temporary.getFile().getFullPathName();
        juce::StringArray args;
        args.add (encoder.executable.getFullPathName());
        if (encoder.isLame)
        {
            args.add ("--silent");
            args.add ("-b");
            args.add (juce::String (clampedKbps));
            args.add ("-q");
            args.add ("0");
            if (metadata.title.isNotEmpty())
                { args.add ("--tt"); args.add (metadata.title); }
            if (metadata.artist.isNotEmpty())
                { args.add ("--ta"); args.add (metadata.artist); }
            if (metadata.hasValidIsrc())
                { args.add ("--tv"); args.add ("TSRC=" + metadata.isrc); }
            args.add (tempWavFile.getFullPathName());
            args.add (outPath);
        }
        else
        {
            args.add ("-y");
            args.add ("-v");
            args.add ("error");
            args.add ("-i");
            args.add (tempWavFile.getFullPathName());
            args.add ("-vn");
            args.add ("-c:a");
            args.add ("libmp3lame");
            args.add ("-b:a");
            args.add (juce::String (clampedKbps) + "k");
            args.add ("-f");
            args.add ("mp3");
            if (metadata.title.isNotEmpty())
                { args.add ("-metadata"); args.add ("title=" + metadata.title); }
            if (metadata.artist.isNotEmpty())
                { args.add ("-metadata"); args.add ("artist=" + metadata.artist); }
            if (metadata.hasValidIsrc())
                { args.add ("-metadata"); args.add ("TSRC=" + metadata.isrc); }
            args.add (outPath);
        }

        juce::ChildProcess proc;
        if (! proc.start (args, 0))
            return false;
        if (! proc.waitForProcessToFinish (120000))
        {
            proc.kill();
            return false;
        }
        if (proc.getExitCode() != 0 || temporary.getFile().getSize() <= 0)
            return false;
        return temporary.overwriteTargetFileWithTemporary();
    }

    // Ogg Vorbis: lossy delivery, for sending a mix to someone rather than
    // archiving it. Chosen over MP3 because JUCE already ships the codec (no
    // new dependency, nothing to vendor) and it is BSD-licensed, so there is no
    // patent or licence question for an AGPLv3 project - where LAME would be a
    // decision, not just a build step. Quality per bitrate is also better.
    //
    // `quality` is JUCE's index into OggVorbisAudioFormat::getQualityOptions()
    // (0 = smallest, 10 = best). Vorbis is variable-bitrate: the number is a
    // quality target, not a fixed kbps.
    inline bool writeOgg (const juce::AudioBuffer<float>& buffer, double sampleRate,
                          const juce::File& file, int quality,
                          const DeliveryMetadata& metadata = {})
    {
        juce::OggVorbisAudioFormat ogg;

        ExportFileTransaction transaction (file);
        auto stream = transaction.createStream();
        if (stream == nullptr)
            return false;

        // Vorbis is float-native and always writes 32-bit internally; asking
        // for a bit depth here would be meaningless, so it is not offered.
        auto options = juce::AudioFormatWriterOptions()
                           .withSampleRate (sampleRate)
                           .withNumChannels (buffer.getNumChannels())
                           .withBitsPerSample (32)
                           .withQualityOptionIndex (
                               juce::jlimit (0, ogg.getQualityOptions().size() - 1, quality));
        if (metadata.title.isNotEmpty())
            options = options.withMetadata (juce::OggVorbisAudioFormat::id3title,
                                            metadata.title);
        if (metadata.artist.isNotEmpty())
            options = options.withMetadata (juce::OggVorbisAudioFormat::id3artist,
                                            metadata.artist);
        if (metadata.hasValidIsrc())
            options = options.withMetadata (juce::OggVorbisAudioFormat::id3comment,
                                            "ISRC=" + metadata.isrc);

        auto writer = ogg.createWriterFor (stream, options);
        if (writer == nullptr)
            return false;

        const bool wrote = writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        writer.reset();
        stream.reset();
        return wrote && transaction.commit();
    }

    // JUCE's FLAC writer does not currently emit Vorbis-comment metadata, so
    // insert a standards-compliant comment block after it closes. Existing
    // metadata blocks and the encoded audio frames are streamed through a
    // TemporaryFile; a failed rewrite leaves the original FLAC untouched.
    inline bool addFlacMetadata (const juce::File& file,
                                 const DeliveryMetadata& metadata)
    {
        if (metadata.isEmpty())
            return true;

        juce::StringArray fields;
        if (metadata.title.isNotEmpty())  fields.add ("TITLE=" + metadata.title);
        if (metadata.artist.isNotEmpty()) fields.add ("ARTIST=" + metadata.artist);
        if (metadata.hasValidIsrc()) fields.add ("ISRC=" + metadata.isrc);
        if (fields.isEmpty())
            return true;

        juce::MemoryOutputStream comments;
        auto writeLittleEndian32 = [&comments] (juce::uint32 value)
        {
            const juce::uint8 bytes[] { static_cast<juce::uint8> (value),
                static_cast<juce::uint8> (value >> 8),
                static_cast<juce::uint8> (value >> 16),
                static_cast<juce::uint8> (value >> 24) };
            comments.write (bytes, sizeof (bytes));
        };
        auto writeUtf8 = [&comments] (const juce::String& text)
        {
            comments.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
        };
        const juce::String vendor ("Dish Soap");
        writeLittleEndian32 (static_cast<juce::uint32> (vendor.getNumBytesAsUTF8()));
        writeUtf8 (vendor);
        writeLittleEndian32 (static_cast<juce::uint32> (fields.size()));
        for (const auto& field : fields)
        {
            writeLittleEndian32 (static_cast<juce::uint32> (field.getNumBytesAsUTF8()));
            writeUtf8 (field);
        }
        if (comments.getDataSize() > 0x00ffffffu)
            return false;

        std::unique_ptr<juce::FileInputStream> input (file.createInputStream());
        if (input == nullptr)
            return false;
        char magic[4] {};
        if (input->read (magic, 4) != 4 || std::memcmp (magic, "fLaC", 4) != 0)
            return false;

        juce::TemporaryFile temporary (file);
        std::unique_ptr<juce::FileOutputStream> output (
            temporary.getFile().createOutputStream());
        if (output == nullptr || ! output->write (magic, 4))
            return false;

        bool reachedLastBlock = false;
        while (! reachedLastBlock)
        {
            juce::uint8 headerBytes[4] {};
            if (input->read (headerBytes, sizeof (headerBytes))
                != static_cast<int> (sizeof (headerBytes)))
                return false;
            const int header = headerBytes[0];
            const int b1 = headerBytes[1], b2 = headerBytes[2], b3 = headerBytes[3];
            const int length = (b1 << 16) | (b2 << 8) | b3;
            if (length < 0 || input->getNumBytesRemaining() < length)
                return false;

            juce::MemoryBlock block;
            if (input->readIntoMemoryBlock (block, length) != static_cast<size_t> (length))
                return false;
            reachedLastBlock = (header & 0x80) != 0;
            const int type = header & 0x7f;
            if (type == 4) // replace, rather than duplicate, a comment block
                continue;

            output->writeByte (static_cast<char> (type)); // clear the last-block flag
            output->writeByte (static_cast<char> (b1));
            output->writeByte (static_cast<char> (b2));
            output->writeByte (static_cast<char> (b3));
            if (! output->write (block.getData(), block.getSize()))
                return false;
        }

        const auto commentBytes = static_cast<int> (comments.getDataSize());
        output->writeByte (static_cast<char> (0x80 | 4));
        output->writeByte (static_cast<char> ((commentBytes >> 16) & 0xff));
        output->writeByte (static_cast<char> ((commentBytes >> 8) & 0xff));
        output->writeByte (static_cast<char> (commentBytes & 0xff));
        const auto audioBytes = input->getNumBytesRemaining();
        if (! output->write (comments.getData(), comments.getDataSize())
            || output->writeFromInputStream (*input, audioBytes) != audioBytes)
            return false;
        output->flush();
        if (output->getStatus().failed()) return false;
        output.reset();
        input.reset();
        return temporary.overwriteTargetFileWithTemporary();
    }

    // FLAC: lossless, ~half the size of WAV. 24-bit by default.
    inline bool writeFlac (const juce::AudioBuffer<float>& buffer, double sampleRate,
                           const juce::File& file, int bitDepth = 24,
                           const DeliveryMetadata& metadata = {}, int dither = 1)
    {
        juce::FlacAudioFormat flac;
        // Commit the encoded audio and metadata together; a tag failure must
        // not replace an earlier master with a partially completed delivery.
        juce::TemporaryFile temporary (file);
        if (! writeWith (flac, buffer, sampleRate, temporary.getFile(), bitDepth, dither)
            || ! addFlacMetadata (temporary.getFile(), metadata))
            return false;
        return temporary.overwriteTargetFileWithTemporary();
    }

    // Back-compat 24-bit shorthand (stem export).
    inline bool writeWav24 (const juce::AudioBuffer<float>& buffer, double sampleRate,
                            const juce::File& file)
    {
        return writeWav (buffer, sampleRate, file, 24);
    }
}
