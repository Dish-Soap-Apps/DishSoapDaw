#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>

namespace dishsoap
{
    class StreamedAudioFile;

    // One audio file. Short sounds are decoded fully into `buffer`; long files
    // keep only a bounded page cache populated by a background reader.
    //
    // The public metadata is immutable after construction. Stream cache pages
    // are published atomically and never changed in place, so the audio thread
    // performs no file I/O, locking, waiting, or allocation.
    struct LoadedSample
    {
        juce::AudioBuffer<float> buffer;
        double sampleRate    = 0.0;
        double lengthSeconds = 0.0;

        juce::int64 getNumSamples() const noexcept;
        int getNumChannels() const noexcept;
        bool isStreamed() const noexcept { return stream != nullptr; }

        // Realtime-safe random access. A cache miss returns silence and queues
        // that page for the read-ahead worker; callers should request the
        // upcoming position once per render block to avoid misses.
        float sampleAt (int channel, juce::int64 sample) const noexcept;
        void copySamplesAt (int channel, juce::int64 firstSample,
                            int numSamples, float* destination) const noexcept;
        // pagesAhead < 0 uses the adaptive policy (8 pages normally, expanding
        // after a real miss). Non-negative values are exact diagnostic/edit
        // requests and deliberately bypass adaptation.
        void requestReadAhead (juce::int64 firstSample, int pagesAhead = -1) const noexcept;

        // Blocking helpers for explicit offline/edit operations. These open a
        // separate reader for streamed files, so they never contend with the
        // playback worker.
        // Optional status distinguishes a successful silent read from missing,
        // changed or unreadable media in destructive offline operations.
        juce::AudioBuffer<float> readRange (juce::int64 firstSample, int numSamples,
                                           bool* readSucceeded = nullptr) const;
        juce::AudioBuffer<float> makeOverview (int maxSamples,
                                                double& overviewSampleRate) const;
        std::shared_ptr<const LoadedSample> makeResidentRange (juce::int64 firstSample,
                                                                int numSamples) const;

        // Test/diagnostic surface: waits only on a non-audio thread.
        bool waitForRange (juce::int64 firstSample, int numSamples,
                           int timeoutMilliseconds) const;
        // True once when realtime playback had to substitute silence for an
        // unavailable stream page. The engine consumes this after rendering a
        // voice and turns it into one sticky disk-dropout count per callback.
        bool consumeStreamCacheMiss() const noexcept;
        // 0 = normal; 1..3 = progressively deeper read-ahead after recent
        // misses. Levels decay automatically after clean playback.
        int streamProtectionLevel() const noexcept;
        int streamReadAheadPages() const noexcept;
        size_t residentBytes() const noexcept;
        size_t streamCacheCapacityBytes() const noexcept;

    private:
        friend class SampleCache;
        juce::File backingFile;
        std::shared_ptr<StreamedAudioFile> stream;
        juce::int64 lengthSamples = 0;
        int channels = 0;
    };

    // Loads audio files and caches them by Source id, so many clips referencing
    // one Source share either one resident decode or one bounded stream cache.
    //
    // MESSAGE THREAD ONLY. Short-file decoding and stream creation happen here;
    // page reads for long files happen on each stream's background worker.
    class SampleCache
    {
    public:
        struct Config
        {
            // One-shots and short loops stay resident. A file must satisfy BOTH
            // limits; this avoids fully decoding a low-channel but hour-long
            // recording while keeping common production samples instant.
            juce::int64 maxResidentBytes = 16 * 1024 * 1024;
            double maxResidentSeconds = 60.0;

            // Per long-file bound. Pages are shared by every clip using that
            // Source; the actual capacity is rounded to whole pages.
            juce::int64 streamCacheBytes = 8 * 1024 * 1024;
        };

        SampleCache();
        explicit SampleCache (Config config);

        // Returns the cached sample for this Source id, loading it on first
        // request. nullptr if the file is missing or undecodable.
        //
        // This DECODES INLINE, so a long file blocks the caller. That is fine
        // for a cache hit and for short internal reads, but an import must not
        // use it - see decode()/adopt() below.
        std::shared_ptr<const LoadedSample> getOrLoad (const juce::String& sourceId,
                                                       const juce::File& file);

        // Decode a file into a LoadedSample WITHOUT touching the cache, so the
        // expensive part of an import can run on a background thread while the
        // UI stays live. `formats` must be a manager owned by the calling
        // thread: the cache's own one remains message-thread property, and
        // nothing here reads or writes the cache map.
        //
        // `shouldCancel` is polled between read chunks and `progress` is called
        // with 0..1 across the file, so a caller can show real progress rather
        // than a spinner. Returns nullptr if the file cannot be read, or if the
        // caller cancelled part-way.
        static std::shared_ptr<const LoadedSample> decode (
            juce::AudioFormatManager& formats,
            const juce::File& file,
            const Config& config,
            const std::function<bool()>& shouldCancel = {},
            const std::function<void (float)>& progress = {});

        // Publish a sample prepared by decode() under a Source id. Message
        // thread, like every other mutation of the cache map. Keeping this
        // separate is what lets model adoption stay on the message thread and
        // inside the caller's undo transaction.
        void adopt (const juce::String& sourceId,
                    std::shared_ptr<const LoadedSample> sample);

        // Return an already prepared sample without touching the filesystem.
        // Snapshot construction, paint/drag callbacks and other latency-sensitive
        // message-thread paths use this so a cache miss becomes silence/a skipped
        // convenience instead of an accidental inline decode.
        std::shared_ptr<const LoadedSample> getIfLoaded (
            const juce::String& sourceId) const noexcept
        {
            if (auto it = cache.find (sourceId); it != cache.end())
                return it->second;
            return nullptr;
        }

        // Formats we can open — used to build file-chooser wildcard patterns.
        juce::String getWildcardPatterns() const;

        // The rules decode() must use so a sample prepared on a worker is
        // identical to one the cache would have produced itself.
        const Config& getConfig() const noexcept { return config; }

        // True when this Source is already decoded, so a preload can skip it
        // rather than reading the file a second time.
        bool isLoaded (const juce::String& sourceId) const
        { return getIfLoaded (sourceId) != nullptr; }

        // Drop a cached decode so the next explicit worker preparation re-reads
        // the file — used when Dish Soap Audio rewrites a Source's media.
        // Engine snapshots keep their shared_ptr alive until retired, so this
        // is safe while playing.
        void invalidate (const juce::String& sourceId) { cache.erase (sourceId); }

    private:
        Config config;
        juce::AudioFormatManager formatManager;
        std::map<juce::String, std::shared_ptr<const LoadedSample>> cache;

        JUCE_DECLARE_NON_COPYABLE (SampleCache)
    };
}
