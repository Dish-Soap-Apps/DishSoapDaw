#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <array>
#include <memory>

namespace dishsoap
{
    // Hands immutable state snapshots from the message thread to the audio
    // thread, lock-free, in both directions:
    //
    //   message thread:  publish(newState)  ──┐
    //                                         ▼ (atomic pointer swap)
    //   audio thread:    acquire() → renders from the snapshot
    //                                         │ (old snapshot, lock-free FIFO)
    //   message thread:  collectGarbage() ◄───┘  deletes retired snapshots
    //
    // Why this dance? The audio thread may not lock (it could be left waiting
    // while the deadline passes → an audible glitch) and may not free memory
    // (deallocation is unbounded). So ownership is transferred with a single
    // atomic exchange, and the *message* thread does all deleting. The audio
    // thread only ever: one exchange, one store. Both wait-free.
    //
    // The snapshot itself must be immutable once published — sharing read-only
    // data needs no synchronisation at all.
    template <typename State>
    class RealtimeStateExchange
    {
    public:
        ~RealtimeStateExchange()
        {
            // Audio must be stopped before this dies; then it's safe to free
            // everything from this (message) thread.
            collectGarbage();
            delete pending.exchange (nullptr);
            delete current;
        }

        // MESSAGE THREAD. Publish a new snapshot; the audio thread picks it up
        // at its next block.
        void publish (std::unique_ptr<State> newState)
        {
            // If the audio thread hasn't consumed the previous pending snapshot
            // yet, the exchange hands it back to us — it was never seen by the
            // audio thread (the exchange is atomic: exactly one side gets it),
            // so deleting it here is safe.
            delete pending.exchange (newState.release());
            collectGarbage();
        }

        // AUDIO THREAD. Returns the current snapshot (may be nullptr before the
        // first publish). Call once at the top of each block.
        State* acquire() noexcept
        {
            if (auto* fresh = pending.exchange (nullptr))
            {
                retire (current);
                current = fresh;
            }
            return current;
        }

        // MESSAGE THREAD. Delete snapshots the audio thread has retired.
        // Called from publish(); also call it periodically (e.g. a UI timer).
        void collectGarbage()
        {
            int start1, size1, start2, size2;
            retiredFifo.prepareToRead (retiredFifo.getNumReady(), start1, size1, start2, size2);

            for (int i = 0; i < size1; ++i) delete retired[(size_t) (start1 + i)];
            for (int i = 0; i < size2; ++i) delete retired[(size_t) (start2 + i)];

            retiredFifo.finishedRead (size1 + size2);
        }

    private:
        void retire (State* old) noexcept   // audio thread
        {
            if (old == nullptr)
                return;

            int start1, size1, start2, size2;
            retiredFifo.prepareToWrite (1, start1, size1, start2, size2);

            if (size1 > 0)
            {
                retired[(size_t) start1] = old;
                retiredFifo.finishedWrite (1);
            }
            else
            {
                // FIFO full — would need 64 publishes between two UI timer
                // ticks. Leak rather than free on the audio thread; flag it
                // loudly in debug builds.
                jassertfalse;
            }
        }

        static constexpr int capacity = 64;

        std::atomic<State*> pending { nullptr };
        State* current = nullptr;                       // audio thread only

        juce::AbstractFifo retiredFifo { capacity };    // audio → message thread
        std::array<State*, capacity> retired {};
    };
}
