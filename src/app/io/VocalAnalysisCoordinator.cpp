#include "VocalAnalysisCoordinator.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <mutex>
#include <sstream>

namespace dishsoap
{
    namespace
    {
        juce::String optionKey (dsp::vocal::Options requested)
        {
            std::ostringstream key;
            key.imbue (std::locale::classic());
            key << std::scientific
                << std::setprecision (std::numeric_limits<double>::max_digits10);
            key << requested.frameSize << ':' << requested.hopSize << ':'
                << requested.minHz << ':' << requested.maxHz << ':'
                << requested.clarityThreshold << ':' << requested.peakThresholdRatio << ':'
                << requested.rmsThreshold << ':'
                << requested.sibilanceHighFrequencyRatio << ':'
                << requested.sibilanceZeroCrossingRate << ':'
                << requested.noteSplitSemitones << ':'
                << requested.noteSplitPersistenceSeconds << ':'
                << requested.bridgeGapSeconds << ':'
                << requested.minimumNoteSeconds;
            return juce::String (key.str());
        }

        juce::String exactNumberKey (double value)
        {
            std::ostringstream key;
            key.imbue (std::locale::classic());
            key << std::scientific
                << std::setprecision (std::numeric_limits<double>::max_digits10)
                << value;
            return juce::String (key.str());
        }

        juce::String cacheKey (const juce::String& fingerprint,
                               double sampleRate,
                               const dsp::vocal::Options& options)
        {
            return fingerprint + "|v7|" + exactNumberKey (sampleRate)
                + "|" + optionKey (options);
        }

        bool validOptions (const dsp::vocal::Options& options) noexcept
        {
            return options.frameSize >= 256 && options.frameSize <= 8192
                && options.hopSize >= 32
                && options.hopSize <= options.frameSize
                && std::isfinite (options.minHz)
                && options.minHz >= 30.0f && options.minHz <= 1000.0f
                && std::isfinite (options.maxHz)
                && options.maxHz >= options.minHz + 1.0f
                && options.maxHz <= 4000.0f
                && std::isfinite (options.clarityThreshold)
                && options.clarityThreshold >= 0.1f
                && options.clarityThreshold <= 0.99f
                && std::isfinite (options.peakThresholdRatio)
                && options.peakThresholdRatio >= 0.8f
                && options.peakThresholdRatio <= 0.999f
                && std::isfinite (options.rmsThreshold)
                && options.rmsThreshold >= 1.0e-6f
                && std::isfinite (options.sibilanceHighFrequencyRatio)
                && options.sibilanceHighFrequencyRatio >= 0.0f
                && options.sibilanceHighFrequencyRatio <= 1.0f
                && std::isfinite (options.sibilanceZeroCrossingRate)
                && options.sibilanceZeroCrossingRate >= 0.0f
                && options.sibilanceZeroCrossingRate <= 1.0f
                && std::isfinite (options.noteSplitSemitones)
                && options.noteSplitSemitones >= 0.25f
                && options.noteSplitSemitones <= 12.0f
                && std::isfinite (options.noteSplitPersistenceSeconds)
                && options.noteSplitPersistenceSeconds >= 0.0
                && options.noteSplitPersistenceSeconds <= 0.5
                && std::isfinite (options.bridgeGapSeconds)
                && options.bridgeGapSeconds >= 0.0
                && options.bridgeGapSeconds <= 0.25
                && std::isfinite (options.minimumNoteSeconds)
                && options.minimumNoteSeconds >= 0.01
                && options.minimumNoteSeconds <= 1.0;
        }
    }

    struct VocalAnalysisCoordinator::SharedState
    {
        struct CacheEntry
        {
            std::shared_ptr<const dsp::vocal::Analysis> analysis;
            juce::uint64 use = 0;
            juce::String sourceFingerprint;
        };

        explicit SharedState (size_t requestedCapacity)
            : capacity (std::clamp (requestedCapacity, (size_t) 1, (size_t) 64)) {}

        mutable std::mutex mutex;
        mutable std::condition_variable changed;
        std::atomic<juce::uint64> activeGeneration { 0 };
        juce::uint64 nextGeneration = 0;
        juce::uint64 useCounter = 0;
        size_t capacity = 8;
        Snapshot current;
        std::map<juce::String, CacheEntry> cache;

        void publish (Snapshot next)
        {
            {
                const std::lock_guard<std::mutex> lock (mutex);
                current = std::move (next);
            }
            changed.notify_all();
        }

        bool publishIfActive (Snapshot next)
        {
            {
                const std::lock_guard<std::mutex> lock (mutex);
                if (activeGeneration.load (std::memory_order_acquire)
                    != next.ticket.generation)
                    return false;
                current = std::move (next);
            }
            changed.notify_all();
            return true;
        }

        bool insertCacheIfActive (const juce::String& key, const juce::String& fingerprint,
                                  juce::uint64 generation,
                                  std::shared_ptr<const dsp::vocal::Analysis> analysis)
        {
            const std::lock_guard<std::mutex> lock (mutex);
            if (activeGeneration.load (std::memory_order_acquire) != generation)
                return false;
            cache[key] = { std::move (analysis), ++useCounter, fingerprint };
            while (cache.size() > capacity)
            {
                const auto oldest = std::min_element (cache.begin(), cache.end(),
                    [] (const auto& left, const auto& right)
                    {
                        return left.second.use < right.second.use;
                    });
                if (oldest == cache.end()) break;
                cache.erase (oldest);
            }
            return true;
        }
    };

    VocalAnalysisCoordinator::VocalAnalysisCoordinator (size_t maximumCacheEntries)
        : shared (std::make_shared<SharedState> (maximumCacheEntries)) {}

    VocalAnalysisCoordinator::~VocalAnalysisCoordinator()
    {
        shared->activeGeneration.fetch_add (1, std::memory_order_acq_rel);
        pool.removeAllJobs (false, 5000);
    }

    VocalAnalysisCoordinator::Ticket VocalAnalysisCoordinator::request (Request requestValue)
    {
        Ticket ticket;
        std::shared_ptr<const dsp::vocal::Analysis> cached;
        const auto decoded = requestValue.decodedSource;
        const bool validDecoded = decoded != nullptr && requestValue.monoSamples == nullptr
            && decoded->getNumChannels() > 0 && decoded->getNumChannels() <= 256
            && decoded->getNumSamples() > 0 && decoded->getNumSamples() <= 500000000
            && (double) decoded->getNumChannels() * decoded->getNumSamples() <= 100000000.0;
        const bool validMono = decoded == nullptr && requestValue.monoSamples != nullptr
            && ! requestValue.monoSamples->empty() && requestValue.monoSamples->size() <= 500000000u;
        bool invalid = requestValue.fingerprint.isEmpty() || (! validDecoded && ! validMono)
            || ! std::isfinite (requestValue.sampleRate)
            || requestValue.sampleRate < 8000.0 || requestValue.sampleRate > 768000.0
            || ! validOptions (requestValue.options);
        {
            const std::lock_guard<std::mutex> lock (shared->mutex);
            ticket = { ++shared->nextGeneration, requestValue.fingerprint };
            shared->activeGeneration.store (ticket.generation, std::memory_order_release);
            if (! invalid)
            {
                const auto key = cacheKey (
                    requestValue.fingerprint, requestValue.sampleRate,
                    requestValue.options);
                if (const auto found = shared->cache.find (key); found != shared->cache.end())
                {
                    found->second.use = ++shared->useCounter;
                    cached = found->second.analysis;
                }
            }
        }
        pool.removeAllJobs (false, 0);
        if (invalid)
        {
            shared->publishIfActive ({ ticket, State::failed, 0.0f, false,
                "Vocal analysis requires bounded mono audio and a source fingerprint.", {} });
            return ticket;
        }
        if (cached != nullptr)
        {
            shared->publishIfActive ({ ticket, State::complete, 1.0f, true, {}, cached });
            return ticket;
        }

        shared->publishIfActive ({ ticket, State::queued, 0.0f, false, {}, {} });
        const auto state = shared;
        const auto key = cacheKey (
            requestValue.fingerprint, requestValue.sampleRate,
            requestValue.options);
        pool.addJob ([state, ticket, key, requestData = std::move (requestValue)]
        {
            if (state->activeGeneration.load (std::memory_order_acquire) != ticket.generation)
                return;
            if (! state->publishIfActive (
                    { ticket, State::analysing, 0.01f, false, {}, {} }))
                return;
            auto mono = requestData.monoSamples;
            if (requestData.decodedSource != nullptr)
            {
                const auto& audio = *requestData.decodedSource;
                auto mixed = std::make_shared<std::vector<float>> ((size_t) audio.getNumSamples(), 0.0f);
                const float scale = 1.0f / (float) audio.getNumChannels();
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                    {
                        if ((sample & 4095) == 0 && state->activeGeneration.load (std::memory_order_acquire)
                            != ticket.generation) return;
                        const auto value = audio.getSample (channel, sample);
                        if (! std::isfinite (value) || std::abs (value) > dsp::vocal::maximumAnalysisSampleMagnitude)
                        {
                            state->publishIfActive ({ ticket, State::failed, 0.0f, false,
                                "Vocal analysis requires finite, bounded decoded samples.", {} });
                            return;
                        }
                        (*mixed)[(size_t) sample] += value * scale;
                    }
                mono = std::move (mixed);
            }
            for (size_t index = 0;
                 index < mono->size(); ++index)
            {
                if ((index & 4095u) == 0u
                    && state->activeGeneration.load (
                        std::memory_order_acquire) != ticket.generation)
                    return;
                const float sample = (*mono)[index];
                if (! std::isfinite (sample)
                    || std::abs (sample)
                        > dsp::vocal::maximumAnalysisSampleMagnitude)
                {
                    state->publishIfActive ({ ticket, State::failed, 0.0f,
                        false,
                        "Vocal analysis requires finite, bounded mono samples.",
                        {} });
                    return;
                }
            }
            const auto totalFrames = std::max<size_t> (1,
                mono->size() > (size_t) requestData.options.frameSize
                    ? 1 + (mono->size()
                        - (size_t) requestData.options.frameSize)
                        / (size_t) std::max (1, requestData.options.hopSize) : 1);
            size_t checkedFrames = 0;
            auto analysis = dsp::vocal::analyse (
                mono->data(),
                (int) mono->size(), requestData.sampleRate,
                requestData.options, [state, ticket, totalFrames, &checkedFrames]
                {
                    if (state->activeGeneration.load (std::memory_order_acquire)
                        != ticket.generation)
                        return true;
                    ++checkedFrames;
                    if (checkedFrames % 8u == 0u)
                    {
                        const float progress = std::clamp (
                            (float) checkedFrames / (float) totalFrames * 0.94f,
                            0.01f, 0.94f);
                        const std::lock_guard<std::mutex> lock (state->mutex);
                        if (state->current.ticket.generation == ticket.generation)
                            state->current.progress = progress;
                    }
                    return false;
                });
            if (analysis.cancelled
                || state->activeGeneration.load (std::memory_order_acquire) != ticket.generation)
                return;
            auto result = std::make_shared<const dsp::vocal::Analysis> (std::move (analysis));
            if (! state->insertCacheIfActive (
                    key, ticket.fingerprint, ticket.generation, result))
                return;
            state->publishIfActive ({ ticket, State::complete, 1.0f, false, {}, result });
        });
        return ticket;
    }

    void VocalAnalysisCoordinator::cancel (Ticket ticket)
    {
        if (! ticket.isValid()) return;
        {
            const std::lock_guard<std::mutex> lock (shared->mutex);
            if (shared->activeGeneration.load (std::memory_order_acquire)
                != ticket.generation)
                return;
            shared->activeGeneration.store (ticket.generation + 1,
                                            std::memory_order_release);
            shared->current = { ticket, State::cancelled, 0.0f, false,
                                "Vocal analysis cancelled.", {} };
        }
        shared->changed.notify_all();
        pool.removeAllJobs (false, 0);
    }

    void VocalAnalysisCoordinator::invalidate (const juce::String& sourceFingerprint)
    {
        if (sourceFingerprint.isEmpty()) return;
        bool cancelledCurrent = false;
        Ticket ticket;
        {
            const std::lock_guard<std::mutex> lock (shared->mutex);
            for (auto item = shared->cache.begin(); item != shared->cache.end();)
                if (item->second.sourceFingerprint == sourceFingerprint)
                    item = shared->cache.erase (item);
                else
                    ++item;
            ticket = shared->current.ticket;
            cancelledCurrent = ticket.fingerprint == sourceFingerprint
                && ! shared->current.finished();
            if (cancelledCurrent)
            {
                shared->activeGeneration.fetch_add (1, std::memory_order_acq_rel);
                shared->current = { ticket, State::cancelled, 0.0f, false,
                                    "Audio changed; vocal analysis was invalidated.", {} };
            }
        }
        if (cancelledCurrent)
        {
            shared->changed.notify_all();
            pool.removeAllJobs (false, 0);
        }
    }

    void VocalAnalysisCoordinator::clearCache()
    {
        const std::lock_guard<std::mutex> lock (shared->mutex);
        shared->cache.clear();
    }

    VocalAnalysisCoordinator::Snapshot VocalAnalysisCoordinator::snapshot() const
    {
        const std::lock_guard<std::mutex> lock (shared->mutex);
        return shared->current;
    }

    bool VocalAnalysisCoordinator::isCurrent (Ticket ticket) const noexcept
    {
        return ticket.isValid()
            && shared->activeGeneration.load (std::memory_order_acquire) == ticket.generation;
    }

    bool VocalAnalysisCoordinator::waitUntilFinished (Ticket ticket,
                                                       int timeoutMilliseconds) const
    {
        if (! ticket.isValid()) return false;
        std::unique_lock<std::mutex> lock (shared->mutex);
        return shared->changed.wait_for (lock,
            std::chrono::milliseconds (std::max (0, timeoutMilliseconds)), [this, ticket]
            {
                return shared->current.ticket.generation != ticket.generation
                    || shared->current.finished();
            });
    }

    size_t VocalAnalysisCoordinator::cachedEntryCount() const
    {
        const std::lock_guard<std::mutex> lock (shared->mutex);
        return shared->cache.size();
    }
}
