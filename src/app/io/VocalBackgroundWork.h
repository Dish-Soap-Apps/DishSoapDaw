#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>

namespace dishsoap::vocal_background
{
    // Process-wide bounded pool: closing a window only cancels its ticket, never
    // waits on file I/O or DSP. Jobs own detached input and never capture a UI
    // object, live ValueTree, lifecycle, or UndoManager. The pool joins at exit.
    inline juce::ThreadPool& pool()
    {
        static juce::ThreadPool workers { 2 };
        return workers;
    }

    struct Context
    {
        std::atomic<bool> cancelled { false };
        std::atomic<float> progress { 0.0f };
        // Optional worker-local adapters for nested stages/batches.
        std::function<bool()> parentCancelled;
        std::function<void (float)> parentProgress;
        bool shouldCancel() const { return cancelled.load (std::memory_order_acquire)
            || (parentCancelled && parentCancelled()); }
        void report (float value)
        {
            progress.store (std::isfinite (value) ? juce::jlimit (0.0f, 1.0f, value) : 0.0f,
                            std::memory_order_relaxed);
            if (parentProgress) parentProgress (progress.load (std::memory_order_relaxed));
        }
    };

    template <typename Result>
    class Work
    {
        struct State : Context
        {
            std::atomic<bool> done { false };
            juce::WaitableEvent finished { true };
            std::unique_ptr<Result> result;
            juce::String error;
        };

    public:
        Work() = default;
        ~Work() { cancel(); }
        Work (const Work&) = delete;
        Work& operator= (const Work&) = delete;

        void start (std::function<Result (Context&)> operation)
        {
            cancel();
            state = std::make_shared<State>();
            // Submission is message-thread only; a rapid cancel/retry cannot
            // grow a queue of expensive jobs without a bound.
            if (pool().getNumJobs() >= 8)
            {
                state->error = "Vocal workers are busy. Try again shortly.";
                state->done.store (true, std::memory_order_release);
                state->finished.signal();
                return;
            }
            pool().addJob ([captured = state, runOperation = std::move (operation)]
            {
                try
                {
                    if (! captured->shouldCancel())
                        captured->result = std::make_unique<Result> (runOperation (*captured));
                }
                catch (const std::exception& error) { captured->error = error.what(); }
                catch (...) { captured->error = "Vocal processing failed unexpectedly."; }
                // Release/acquire protects result/error. After publication the
                // worker never touches either; only the owner may consume them.
                captured->done.store (true, std::memory_order_release);
                captured->finished.signal();
            });
        }

        void cancel() noexcept
        {
            if (state != nullptr) state->cancelled.store (true, std::memory_order_release);
        }
        void clear() noexcept { cancel(); state.reset(); }
        bool active() const noexcept { return state != nullptr; }
        bool done() const noexcept { return state != nullptr && state->done.load (std::memory_order_acquire); }
        float progress() const noexcept { return state != nullptr ? state->progress.load() : 0.0f; }
        juce::String error() const { return done() ? state->error : juce::String(); }
        std::unique_ptr<Result> take()
        {
            if (! done()) return {};
            if (state->shouldCancel()) { clear(); return {}; }
            auto result = std::move (state->result);
            state.reset();
            return result;
        }
        // Tests/offline callers only. UI uses done()/take(), never this wait.
        bool wait (int milliseconds) const { return state != nullptr && state->finished.wait (milliseconds); }

    private:
        std::shared_ptr<State> state;
    };
}
