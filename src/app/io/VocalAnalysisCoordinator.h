#pragma once

#include "../../shared/dsp/VocalPitchAnalysis.h"

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <memory>
#include <vector>

namespace dishsoap
{
    class VocalAnalysisCoordinator
    {
    public:
        enum class State { idle, queued, analysing, complete, cancelled, failed };

        struct Ticket
        {
            juce::uint64 generation = 0;
            juce::String fingerprint;
            bool isValid() const noexcept { return generation != 0 && fingerprint.isNotEmpty(); }
        };

        struct Request
        {
            juce::String fingerprint;
            std::shared_ptr<const std::vector<float>> monoSamples;
            double sampleRate = 0.0;
            dsp::vocal::Options options;
            // Alternative immutable input. Downmix on the worker, and release
            // that temporary when analysis finishes rather than retaining it
            // for the whole lifetime of a vocal editor.
            std::shared_ptr<const juce::AudioBuffer<float>> decodedSource {};
        };

        struct Snapshot
        {
            Ticket ticket;
            State state = State::idle;
            float progress = 0.0f;
            bool fromCache = false;
            juce::String error;
            std::shared_ptr<const dsp::vocal::Analysis> analysis;
            bool finished() const noexcept
            {
                return state == State::complete || state == State::cancelled
                    || state == State::failed;
            }
        };

        explicit VocalAnalysisCoordinator (size_t maximumCacheEntries = 8);
        ~VocalAnalysisCoordinator();

        Ticket request (Request);
        void cancel (Ticket);
        void invalidate (const juce::String& sourceFingerprint);
        void clearCache();

        Snapshot snapshot() const;
        bool isCurrent (Ticket) const noexcept;
        bool waitUntilFinished (Ticket, int timeoutMilliseconds) const;
        size_t cachedEntryCount() const;

    private:
        struct SharedState;
        std::shared_ptr<SharedState> shared;
        juce::ThreadPool pool { 1 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalAnalysisCoordinator)
    };
}
