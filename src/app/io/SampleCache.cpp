#include "SampleCache.h"

#include <juce_events/juce_events.h>   // JUCE_ASSERT_MESSAGE_THREAD
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace dishsoap
{
    // A lock-free-to-read page cache around one AudioFormatReader. Only this
    // object's worker thread touches the reader. Playback atomically acquires
    // immutable pages; audio/message-thread hints share a bounded lock-free
    // request ring (MPSC, one background consumer).
    class StreamedAudioFile final : private juce::Thread
    {
    public:
        static constexpr int pageSamples = 32768;

        StreamedAudioFile (juce::File sourceFile,
                           std::unique_ptr<juce::AudioFormatReader> sourceReader,
                           juce::int64 cacheBudgetBytes)
            : juce::Thread ("Dish Soap stream: " + sourceFile.getFileName()),
              file (std::move (sourceFile)),
              reader (std::move (sourceReader))
        {
            sampleRate = reader->sampleRate;
            lengthSamples = reader->lengthInSamples;
            channels = juce::jmax (1, (int) reader->numChannels);

            const auto bytesPerPage = (juce::int64) pageSamples * channels
                                    * (juce::int64) sizeof (float);
            slotCount = (int) juce::jlimit<juce::int64> (
                4, 128, juce::jmax<juce::int64> (1, cacheBudgetBytes / bytesPerPage));
            slotCount -= slotCount % ways;
            setCount = slotCount / ways;
            slots = std::make_unique<std::atomic<const Page*>[]> ((size_t) slotCount);
            owners.resize ((size_t) slotCount);
            for (int i = 0; i < slotCount; ++i)
                slots[(size_t) i].store (nullptr, std::memory_order_relaxed);
            nextVictim.resize ((size_t) setCount, 0);
            wanted = std::make_unique<std::atomic<juce::int64>[]> ((size_t) slotCount);
            for (int i = 0; i < slotCount; ++i)
                wanted[(size_t) i].store (-1, std::memory_order_relaxed);
            for (auto& page : urgentPages)
                page.store (-1, std::memory_order_relaxed);

            // Warm the beginning synchronously. Import remains fast (one
            // 32k-sample page), while a file auditioned immediately after a
            // browser click never starts with an avoidable silent block.
            publishPage (0);
            startThread (juce::Thread::Priority::low);
        }

        ~StreamedAudioFile() override
        {
            signalThreadShouldExit();
            notify();
            stopThread (3000);
        }

        float sampleAt (int channel, juce::int64 position) noexcept
        {
            if (position < 0 || position >= lengthSamples || channel < 0 || channel >= channels)
                return 0.0f;

            const auto pageIndex = position / pageSamples;
            if (auto guard = acquirePage (pageIndex))
            {
                return guard.page->samples.getSample (
                    channel, (int) (position - pageIndex * pageSamples));
            }

            if (! cacheMissed.exchange (true, std::memory_order_relaxed))
                recordCacheMiss();
            requestUrgentPage (pageIndex);
            return 0.0f;
        }

        void copySamplesAt (int channel, juce::int64 firstSample,
                            int numSamples, float* destination) noexcept
        {
            if (destination == nullptr || numSamples <= 0)
                return;
            if (channel < 0 || channel >= channels || lengthSamples <= 0)
            {
                juce::FloatVectorOperations::clear (destination, numSamples);
                return;
            }

            int written = 0;
            while (written < numSamples)
            {
                const auto position = firstSample + written;
                if (position < 0)
                {
                    const int count = juce::jmin (
                        numSamples - written,
                        (int) juce::jmin<juce::int64> (-position, numSamples - written));
                    const float edge = sampleAt (channel, 0);
                    juce::FloatVectorOperations::fill (destination + written, edge, count);
                    written += count;
                    continue;
                }
                if (position >= lengthSamples)
                {
                    const float edge = sampleAt (channel, lengthSamples - 1);
                    juce::FloatVectorOperations::fill (
                        destination + written, edge, numSamples - written);
                    break;
                }

                const auto pageIndex = position / pageSamples;
                const int offset = (int) (position - pageIndex * pageSamples);
                const int count = juce::jmin (
                    numSamples - written,
                    (int) juce::jmin<juce::int64> (
                        pageSamples - offset, lengthSamples - position));
                if (auto guard = acquirePage (pageIndex))
                {
                    juce::FloatVectorOperations::copy (
                        destination + written,
                        guard.page->samples.getReadPointer (channel, offset), count);
                }
                else
                {
                    juce::FloatVectorOperations::clear (destination + written, count);
                    if (! cacheMissed.exchange (true, std::memory_order_relaxed))
                        recordCacheMiss();
                    requestUrgentPage (pageIndex);
                }
                written += count;
            }
        }

        void requestReadAhead (juce::int64 firstSample, int pagesAhead) noexcept
        {
            if (lengthSamples <= 0)
                return;

            const auto first = juce::jlimit<juce::int64> (
                0, (lengthSamples - 1) / pageSamples,
                juce::jmax<juce::int64> (0, firstSample) / pageSamples);

            requestUrgentPage (first);              // what the next block needs
            if (first > 0) requestUrgentPage (first - 1); // sinc taps across a seek boundary

            const int requested = pagesAhead < 0 ? adaptiveReadAheadPages() : pagesAhead;
            const int bounded = juce::jlimit (0, juce::jmin (16, slotCount - 2), requested);
            const auto lastPage = (lengthSamples - 1) / pageSamples;
            for (int i = 1; i <= bounded && first + i <= lastPage; ++i)
                requestPage (first + i);
        }

        bool waitForRange (juce::int64 firstSample, int numSamples,
                           int timeoutMilliseconds)
        {
            if (numSamples <= 0)
                return true;

            requestReadAhead (firstSample,
                2 + (int) ((numSamples + pageSamples - 1) / pageSamples));
            const auto deadline = juce::Time::getMillisecondCounter()
                                + (juce::uint32) juce::jmax (0, timeoutMilliseconds);
            do
            {
                if (hasRange (firstSample, numSamples))
                    return true;
                juce::Thread::sleep (2);
            }
            while (juce::Time::getMillisecondCounter() < deadline);
            return hasRange (firstSample, numSamples);
        }

        juce::AudioBuffer<float> readRange (juce::int64 firstSample,
                                             int numSamples, bool* readSucceeded = nullptr) const
        {
            if (readSucceeded != nullptr) *readSucceeded = false;
            juce::AudioBuffer<float> out (channels, juce::jmax (0, numSamples));
            out.clear();
            if (numSamples <= 0)
                return out;

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> local (formats.createReaderFor (file));
            if (local == nullptr)
                return out;

            if (readSucceeded != nullptr
                && (local->lengthInSamples != lengthSamples
                    || (int) local->numChannels != channels
                    || ! juce::exactlyEqual (local->sampleRate, sampleRate)))
                return out;

            const auto start = juce::jmax<juce::int64> (0, firstSample);
            const int destOffset = firstSample < 0
                ? juce::jmin (numSamples, (int) juce::jmin<juce::int64> (-firstSample, numSamples))
                : 0;
            const int available = (int) juce::jlimit<juce::int64> (
                0, numSamples - destOffset, lengthSamples - start);
            if (available > 0)
            {
                const bool ok = local->read (&out, destOffset, available, start, true, true);
                if (readSucceeded != nullptr)
                    *readSucceeded = ok && destOffset == 0 && available == numSamples;
            }
            return out;
        }

        juce::AudioBuffer<float> makeOverview (int maxSamples,
                                                double& overviewRate) const
        {
            const int outSamples = (int) juce::jlimit<juce::int64> (
                1, juce::jmax (1, maxSamples), lengthSamples);
            juce::AudioBuffer<float> out (channels, outSamples);
            out.clear();
            overviewRate = sampleRate * (double) outSamples
                         / (double) juce::jmax<juce::int64> (1, lengthSamples);

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> local (formats.createReaderFor (file));
            if (local == nullptr)
                return out;

            juce::AudioBuffer<float> chunk (channels, pageSamples);
            std::vector<float> magnitudes ((size_t) channels * (size_t) outSamples, -1.0f);
            for (juce::int64 sourceStart = 0; sourceStart < lengthSamples;
                 sourceStart += pageSamples)
            {
                const int count = (int) juce::jmin<juce::int64> (
                    pageSamples, lengthSamples - sourceStart);
                chunk.clear();
                local->read (&chunk, 0, count, sourceStart, true, true);
                for (int i = 0; i < count; ++i)
                {
                    const int dst = (int) juce::jmin<juce::int64> (
                        outSamples - 1,
                        ((sourceStart + i) * (juce::int64) outSamples) / lengthSamples);
                    for (int ch = 0; ch < channels; ++ch)
                    {
                        const float value = chunk.getSample (ch, i);
                        auto& magnitude = magnitudes[(size_t) ch * (size_t) outSamples
                                                   + (size_t) dst];
                        if (std::abs (value) > magnitude)
                        {
                            magnitude = std::abs (value);
                            out.setSample (ch, dst, value);
                        }
                    }
                }
            }
            return out;
        }

        juce::int64 getLengthSamples() const noexcept { return lengthSamples; }
        int getNumChannels() const noexcept { return channels; }
        double getSampleRate() const noexcept { return sampleRate; }
        size_t capacityBytes() const noexcept
        {
            return (size_t) slotCount * (size_t) pageSamples * (size_t) channels
                 * sizeof (float);
        }
        bool consumeCacheMiss() noexcept
        {
            return cacheMissed.exchange (false, std::memory_order_relaxed);
        }
        int protectionLevel() const noexcept
        {
            const int stored = protection.load (std::memory_order_relaxed);
            if (stored <= 0)
                return 0;
            const auto elapsed = juce::Time::getMillisecondCounter()
                               - lastProtectionMissMs.load (std::memory_order_relaxed);
            return juce::jmax (0, stored - (int) (elapsed / protectionDecayMs));
        }
        int adaptiveReadAheadPages() const noexcept
        {
            static constexpr int pages[] { 8, 10, 13, 16 };
            return juce::jmin (juce::jmax (0, slotCount - 2),
                               pages[protectionLevel()]);
        }

    private:
        struct Page
        {
            juce::int64 index = -1;
            juce::AudioBuffer<float> samples;
        };

        static constexpr unsigned requestCapacity = 256;
        static constexpr unsigned urgentCapacity = 8;
        static constexpr int maxHazardSlots = 32;
        static constexpr juce::uint32 protectionDecayMs = 10000;

        struct PageGuard
        {
            const StreamedAudioFile* owner = nullptr;
            const Page* page = nullptr;
            int hazardSlot = -1;

            PageGuard() = default;
            PageGuard (const StreamedAudioFile* o, const Page* p, int slot) noexcept
                : owner (o), page (p), hazardSlot (slot) {}
            PageGuard (const PageGuard&) = delete;
            PageGuard& operator= (const PageGuard&) = delete;
            PageGuard (PageGuard&& other) noexcept
                : owner (other.owner), page (other.page), hazardSlot (other.hazardSlot)
            {
                other.owner = nullptr;
                other.page = nullptr;
                other.hazardSlot = -1;
            }
            ~PageGuard() noexcept
            {
                if (owner != nullptr && hazardSlot >= 0)
                    owner->releaseHazardSlot (hazardSlot);
            }
            explicit operator bool() const noexcept { return page != nullptr; }
        };

        void recordCacheMiss() noexcept
        {
            const auto now = juce::Time::getMillisecondCounter();
            const int raised = juce::jmin (3, protectionLevel() + 1);
            lastProtectionMissMs.store (now, std::memory_order_relaxed);
            protection.store (raised, std::memory_order_relaxed);
        }

        int setFor (juce::int64 pageIndex) const noexcept
        {
            return (int) (pageIndex % setCount);
        }

        int claimHazardSlot() const noexcept
        {
            auto mask = hazardMask.load (std::memory_order_relaxed);
            while (mask != ~0u)
            {
                int bit = 0;
                while (bit < maxHazardSlots && ((mask >> bit) & 1u) != 0u)
                    ++bit;
                if (bit >= maxHazardSlots)
                    return -1;
                const std::uint32_t next = mask | (1u << bit);
                if (hazardMask.compare_exchange_weak (
                        mask, next, std::memory_order_acquire, std::memory_order_relaxed))
                    return bit;
            }
            return -1;
        }

        void releaseHazardSlot (int slotIndex) const noexcept
        {
            hazards[(size_t) slotIndex].store (nullptr, std::memory_order_seq_cst);
            hazardMask.fetch_and (~(1u << slotIndex), std::memory_order_release);
        }

        PageGuard acquirePage (juce::int64 pageIndex) const noexcept
        {
            const int hazardSlot = claimHazardSlot();
            if (hazardSlot < 0)
                return {};

            const int first = setFor (pageIndex) * ways;
            for (int way = 0; way < ways; ++way)
            {
                const auto slot = (size_t) (first + way);
                const Page* page = nullptr;
                do
                {
                    page = slots[slot].load (std::memory_order_seq_cst);
                    hazards[(size_t) hazardSlot].store (page, std::memory_order_seq_cst);
                }
                while (page != slots[slot].load (std::memory_order_seq_cst));

                if (page != nullptr && page->index == pageIndex)
                    return PageGuard (this, page, hazardSlot);
                hazards[(size_t) hazardSlot].store (nullptr, std::memory_order_seq_cst);
            }
            releaseHazardSlot (hazardSlot);
            return {};
        }

        bool pageIsLoadedRealtime (juce::int64 pageIndex) const noexcept
        {
            return (bool) acquirePage (pageIndex);
        }

        bool pageIsLoadedByWorker (juce::int64 pageIndex) const noexcept
        {
            const int first = setFor (pageIndex) * ways;
            for (int way = 0; way < ways; ++way)
                if (const auto* page = owners[(size_t) (first + way)].get();
                    page != nullptr && page->index == pageIndex)
                    return true;
            return false;
        }

        bool hasRange (juce::int64 firstSample, int numSamples) const noexcept
        {
            const auto first = juce::jmax<juce::int64> (0, firstSample) / pageSamples;
            const auto endSample = juce::jmin<juce::int64> (
                lengthSamples, juce::jmax<juce::int64> (0, firstSample) + numSamples);
            if (endSample <= 0)
                return true;
            const auto last = (endSample - 1) / pageSamples;
            for (auto page = first; page <= last; ++page)
                if (! pageIsLoadedRealtime (page))
                    return false;
            return true;
        }

        void requestPage (juce::int64 pageIndex) noexcept
        {
            if (pageIndex < 0 || pageIndex * pageSamples >= lengthSamples)
                return;

            const auto wantedSlot = (int) (pageIndex % slotCount);
            if (wanted[(size_t) wantedSlot].exchange (pageIndex, std::memory_order_acq_rel)
                == pageIndex)
                return;   // already queued or being decoded

            juce::uint64 ticket = requestWrite.load (std::memory_order_relaxed);
            bool claimed = false;
            for (int attempt = 0; attempt < 3; ++attempt)
            {
                if (ticket - requestRead.load (std::memory_order_acquire)
                    >= requestCapacity)
                    break;
                if (requestWrite.compare_exchange_weak (
                        ticket, ticket + 1, std::memory_order_acq_rel,
                        std::memory_order_relaxed))
                {
                    claimed = true;
                    break;
                }
            }
            if (! claimed)
            {
                wanted[(size_t) wantedSlot].store (-1, std::memory_order_release);
                return;   // bounded queue: a later block will retry
            }

            auto& request = requests[(size_t) (ticket % requestCapacity)];
            request.page = pageIndex;
            request.ready.store (true, std::memory_order_release);
        }

        // Current-position misses must not sit behind speculative read-ahead.
        // Eight lock-free mailboxes are enough to retain simultaneous distant
        // voices without making the realtime producer wait on the disk thread.
        void requestUrgentPage (juce::int64 pageIndex) noexcept
        {
            if (pageIndex < 0 || pageIndex * pageSamples >= lengthSamples)
                return;
            urgentPages[(size_t) (pageIndex % urgentCapacity)]
                .store (pageIndex, std::memory_order_release);
        }

        bool popUrgentPage (juce::int64& pageIndex) noexcept
        {
            for (unsigned checked = 0; checked < urgentCapacity; ++checked)
            {
                const auto slot = (urgentCursor + checked) % urgentCapacity;
                if (const auto page = urgentPages[(size_t) slot].exchange (
                        -1, std::memory_order_acq_rel); page >= 0)
                {
                    urgentCursor = (slot + 1) % urgentCapacity;
                    pageIndex = page;
                    return true;
                }
            }
            return false;
        }

        bool popRequest (juce::int64& pageIndex) noexcept
        {
            const auto read = requestRead.load (std::memory_order_relaxed);
            if (read == requestWrite.load (std::memory_order_acquire))
                return false;
            auto& request = requests[(size_t) (read % requestCapacity)];
            if (! request.ready.load (std::memory_order_acquire))
                return false;   // a producer claimed the slot but has not published it yet
            pageIndex = request.page;
            request.ready.store (false, std::memory_order_release);
            requestRead.store (read + 1, std::memory_order_release);
            return true;
        }

        void publishPage (juce::int64 pageIndex)
        {
            if (pageIndex < 0 || pageIndex * pageSamples >= lengthSamples
                || pageIsLoadedByWorker (pageIndex))
                return;

            auto page = std::make_unique<Page>();
            page->index = pageIndex;
            page->samples.setSize (channels, pageSamples);
            page->samples.clear();
            reader->read (&page->samples, 0, pageSamples,
                          pageIndex * pageSamples, true, true);

            const int set = setFor (pageIndex);
            const int first = set * ways;
            int slot = -1;
            for (int way = 0; way < ways; ++way)
                if (slots[(size_t) (first + way)].load (
                        std::memory_order_seq_cst) == nullptr)
                {
                    slot = first + way;
                    break;
                }
            if (slot < 0)
            {
                slot = first + nextVictim[(size_t) set];
                nextVictim[(size_t) set] = (nextVictim[(size_t) set] + 1) % ways;
            }

            auto old = std::move (owners[(size_t) slot]);
            owners[(size_t) slot] = std::move (page);
            slots[(size_t) slot].store (
                owners[(size_t) slot].get(), std::memory_order_seq_cst);
            if (old != nullptr)
            {
                auto evictedIndex = old->index;
                wanted[(size_t) (evictedIndex % slotCount)].compare_exchange_strong (
                    evictedIndex, -1, std::memory_order_acq_rel, std::memory_order_relaxed);
                retired.push_back ({ std::move (old) });
            }
            wanted[(size_t) (pageIndex % slotCount)].store (
                pageIndex, std::memory_order_release);
            reclaimRetired();
        }

        void reclaimRetired()
        {
            std::array<const Page*, maxHazardSlots> active {};
            for (int i = 0; i < maxHazardSlots; ++i)
                active[(size_t) i] = hazards[(size_t) i].load (std::memory_order_seq_cst);

            retired.erase (std::remove_if (retired.begin(), retired.end(),
                [&active] (const Retired& r)
                {
                    const auto* ptr = r.page.get();
                    return std::none_of (active.begin(), active.end(),
                        [ptr] (const Page* p) { return p == ptr; });
                }),
                retired.end());
        }

        void run() override
        {
            while (! threadShouldExit())
            {
                juce::int64 page = -1;
                if (popUrgentPage (page) || popRequest (page))
                {
                    publishPage (page);
                    continue;
                }

                // Old pages remain retained briefly so eviction can never make
                // the audio thread ever observe freed storage.
                reclaimRetired();
                wait (2);
            }
        }

        struct Retired
        {
            std::unique_ptr<Page> page;
        };

        struct Request
        {
            std::atomic<bool> ready { false };
            juce::int64 page = -1;
        };

        juce::File file;
        std::unique_ptr<juce::AudioFormatReader> reader;
        double sampleRate = 0.0;
        juce::int64 lengthSamples = 0;
        int channels = 0;
        static constexpr int ways = 4;
        int slotCount = 0, setCount = 0;

        std::unique_ptr<std::atomic<const Page*>[]> slots;
        std::vector<std::unique_ptr<Page>> owners;   // worker thread only
        mutable std::array<std::atomic<const Page*>, maxHazardSlots> hazards {}; // per-reader hazard slots
        mutable std::atomic<std::uint32_t> hazardMask { 0 };
        std::vector<int> nextVictim;   // worker thread only
        std::unique_ptr<std::atomic<juce::int64>[]> wanted;
        std::array<Request, requestCapacity> requests {};
        std::array<std::atomic<juce::int64>, urgentCapacity> urgentPages {};
        unsigned urgentCursor = 0;   // worker thread only
        std::atomic<juce::uint64> requestWrite { 0 }, requestRead { 0 };
        std::atomic<bool> cacheMissed { false };
        std::atomic<int> protection { 0 };
        std::atomic<juce::uint32> lastProtectionMissMs { 0 };
        std::vector<Retired> retired;   // worker thread only
    };

    juce::int64 LoadedSample::getNumSamples() const noexcept
    {
        return stream != nullptr ? stream->getLengthSamples()
                                 : (juce::int64) buffer.getNumSamples();
    }

    int LoadedSample::getNumChannels() const noexcept
    {
        return stream != nullptr ? stream->getNumChannels() : buffer.getNumChannels();
    }

    float LoadedSample::sampleAt (int channel, juce::int64 sample) const noexcept
    {
        if (stream != nullptr)
            return stream->sampleAt (channel, sample);
        if (channel < 0 || channel >= buffer.getNumChannels()
            || sample < 0 || sample >= buffer.getNumSamples())
            return 0.0f;
        return buffer.getSample (channel, (int) sample);
    }

    void LoadedSample::copySamplesAt (int channel, juce::int64 firstSample,
                                      int numSamples, float* destination) const noexcept
    {
        if (stream != nullptr)
        {
            stream->copySamplesAt (channel, firstSample, numSamples, destination);
            return;
        }
        if (destination == nullptr || numSamples <= 0)
            return;
        if (channel < 0 || channel >= buffer.getNumChannels()
            || buffer.getNumSamples() <= 0)
        {
            juce::FloatVectorOperations::clear (destination, numSamples);
            return;
        }
        for (int i = 0; i < numSamples; ++i)
        {
            const auto sample = juce::jlimit<juce::int64> (
                0, buffer.getNumSamples() - 1, firstSample + i);
            destination[i] = buffer.getSample (channel, (int) sample);
        }
    }

    void LoadedSample::requestReadAhead (juce::int64 firstSample, int pagesAhead) const noexcept
    {
        if (stream != nullptr)
            stream->requestReadAhead (firstSample, pagesAhead);
    }

    juce::AudioBuffer<float> LoadedSample::readRange (juce::int64 firstSample,
                                                       int numSamples, bool* readSucceeded) const
    {
        if (stream != nullptr)
            return stream->readRange (firstSample, numSamples, readSucceeded);

        if (readSucceeded != nullptr) *readSucceeded = false;

        if (readSucceeded != nullptr && backingFile != juce::File())
        {
            // A safety-checked destructive read must verify today's file, not a
            // resident decode cached before an untracked external replacement.
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (backingFile));
            if (reader == nullptr || reader->lengthInSamples != getNumSamples()
                || (int) reader->numChannels != getNumChannels()
                || ! juce::exactlyEqual (reader->sampleRate, sampleRate)
                || firstSample < 0 || numSamples <= 0 || firstSample > getNumSamples() - numSamples)
                return {};
            juce::AudioBuffer<float> fresh (getNumChannels(), numSamples);
            fresh.clear();
            *readSucceeded = reader->read (&fresh, 0, numSamples, firstSample, true, true);
            return fresh;
        }

        juce::AudioBuffer<float> out (buffer.getNumChannels(), juce::jmax (0, numSamples));
        out.clear();
        if (numSamples <= 0)
            return out;

        if (firstSample > std::numeric_limits<int>::max()) return out;

        const int sourceStart = (int) juce::jmax<juce::int64> (0, firstSample);
        const int destStart = firstSample < 0
            ? juce::jmin (numSamples, (int) juce::jmin<juce::int64> (-firstSample, numSamples))
            : 0;
        const int available = juce::jlimit (
            0, numSamples - destStart, buffer.getNumSamples() - sourceStart);
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            if (available > 0)
                out.copyFrom (ch, destStart, buffer, ch, sourceStart, available);
        if (readSucceeded != nullptr)
            *readSucceeded = buffer.getNumChannels() > 0 && destStart == 0 && available == numSamples;
        return out;
    }

    juce::AudioBuffer<float> LoadedSample::makeOverview (
        int maxSamples, double& overviewSampleRate) const
    {
        if (stream != nullptr)
            return stream->makeOverview (maxSamples, overviewSampleRate);

        overviewSampleRate = sampleRate;
        if (buffer.getNumSamples() <= maxSamples)
            return buffer;

        const int outSamples = juce::jmax (1, maxSamples);
        juce::AudioBuffer<float> out (buffer.getNumChannels(), outSamples);
        out.clear();
        overviewSampleRate = sampleRate * (double) outSamples
                           / (double) buffer.getNumSamples();
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            for (int dst = 0; dst < outSamples; ++dst)
            {
                const int begin = (int) ((juce::int64) dst * buffer.getNumSamples()
                                         / outSamples);
                const int end = juce::jmax (
                    begin + 1, (int) ((juce::int64) (dst + 1) * buffer.getNumSamples()
                                      / outSamples));
                float chosen = 0.0f;
                for (int i = begin; i < end; ++i)
                    if (std::abs (buffer.getSample (ch, i)) > std::abs (chosen))
                        chosen = buffer.getSample (ch, i);
                out.setSample (ch, dst, chosen);
            }
        return out;
    }

    std::shared_ptr<const LoadedSample> LoadedSample::makeResidentRange (
        juce::int64 firstSample, int numSamples) const
    {
        auto result = std::make_shared<LoadedSample>();
        result->buffer = readRange (firstSample, numSamples);
        result->sampleRate = sampleRate;
        result->lengthSeconds = sampleRate > 0.0 ? numSamples / sampleRate : 0.0;
        result->lengthSamples = numSamples;
        result->channels = result->buffer.getNumChannels();
        return result;
    }

    bool LoadedSample::waitForRange (juce::int64 firstSample, int numSamples,
                                     int timeoutMilliseconds) const
    {
        return stream == nullptr
            || stream->waitForRange (firstSample, numSamples, timeoutMilliseconds);
    }

    bool LoadedSample::consumeStreamCacheMiss() const noexcept
    {
        return stream != nullptr && stream->consumeCacheMiss();
    }

    int LoadedSample::streamProtectionLevel() const noexcept
    {
        return stream != nullptr ? stream->protectionLevel() : 0;
    }

    int LoadedSample::streamReadAheadPages() const noexcept
    {
        return stream != nullptr ? stream->adaptiveReadAheadPages() : 0;
    }

    size_t LoadedSample::residentBytes() const noexcept
    {
        return (size_t) buffer.getNumChannels() * (size_t) buffer.getNumSamples()
             * sizeof (float);
    }

    size_t LoadedSample::streamCacheCapacityBytes() const noexcept
    {
        return stream != nullptr ? stream->capacityBytes() : 0;
    }

    SampleCache::SampleCache()
        : SampleCache (Config {})
    {}

    SampleCache::SampleCache (Config requestedConfig)
        : config (requestedConfig)
    {
        formatManager.registerBasicFormats();   // WAV, AIFF, FLAC, Ogg, (+ CoreAudio formats on macOS)
    }

    std::shared_ptr<const LoadedSample> SampleCache::getOrLoad (const juce::String& sourceId,
                                                                const juce::File& file)
    {
        // Headless engine tests intentionally have no MessageManager. In the
        // app, assert the documented message-thread contract when one exists.
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            JUCE_ASSERT_MESSAGE_THREAD

        if (auto it = cache.find (sourceId); it != cache.end())
            return it->second;

        auto sample = decode (formatManager, file, config);
        if (sample == nullptr)
            return nullptr;

        cache[sourceId] = sample;
        return sample;
    }

    std::shared_ptr<const LoadedSample> SampleCache::decode (
        juce::AudioFormatManager& formats,
        const juce::File& file,
        const Config& config,
        const std::function<bool()>& shouldCancel,
        const std::function<void (float)>& progress)
    {
        auto cancelled = [&shouldCancel] { return shouldCancel && shouldCancel(); };
        if (cancelled())
            return nullptr;

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0.0)
            return nullptr;

        auto sample = std::make_shared<LoadedSample>();
        sample->backingFile = file;
        sample->sampleRate    = reader->sampleRate;
        sample->lengthSeconds = (double) reader->lengthInSamples / reader->sampleRate;
        sample->lengthSamples = reader->lengthInSamples;
        sample->channels      = juce::jmax (1, (int) reader->numChannels);

        const auto decodedBytes = reader->lengthInSamples
                                * (juce::int64) sample->channels
                                * (juce::int64) sizeof (float);
        const bool keepResident = decodedBytes <= config.maxResidentBytes
                               && sample->lengthSeconds <= config.maxResidentSeconds
                               && reader->lengthInSamples <= std::numeric_limits<int>::max();

        if (keepResident)
        {
            const auto total = (juce::int64) reader->lengthInSamples;
            sample->buffer.setSize (sample->channels, (int) total);

            // Read in chunks rather than one blocking call, so an import can
            // report real progress through a long file and stop promptly when
            // the user cancels instead of finishing the whole decode first.
            constexpr juce::int64 chunkSamples = 1 << 16;
            for (juce::int64 position = 0; position < total; position += chunkSamples)
            {
                if (cancelled())
                    return nullptr;
                const auto count = std::min (chunkSamples, total - position);
                reader->read (&sample->buffer, (int) position, (int) count,
                              position, true, true);
                if (progress)
                    progress ((float) ((double) (position + count) / (double) total));
            }
            if (total == 0 && progress)
                progress (1.0f);
        }
        else
        {
            // A streamed file only opens its page cache here; there is no full
            // decode to report progress through.
            sample->stream = std::make_shared<StreamedAudioFile> (
                file, std::move (reader), config.streamCacheBytes);
            if (progress)
                progress (1.0f);
        }

        return sample;
    }

    void SampleCache::adopt (const juce::String& sourceId,
                             std::shared_ptr<const LoadedSample> sample)
    {
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            JUCE_ASSERT_MESSAGE_THREAD
        if (sample != nullptr)
            cache[sourceId] = std::move (sample);
    }

    juce::String SampleCache::getWildcardPatterns() const
    {
        return formatManager.getWildcardForAllFormats();
    }
}
