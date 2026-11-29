#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <cmath>
#include <functional>
#include "PluginStateFingerprint.h"

namespace dishsoap
{
    struct PluginParamWatcher : private juce::AudioProcessorParameter::Listener
    {
        PluginParamWatcher (juce::String id, int index, juce::AudioProcessorParameter& p)
            : nodeId (std::move (id)), paramIndex (index), parameter (&p),
              messageThreadId (juce::Thread::getCurrentThreadId())
        {
            latest.store (p.getValue(), std::memory_order_relaxed);
            gestureStart.store (p.getValue(), std::memory_order_relaxed);
            p.addListener (this);
        }

        ~PluginParamWatcher() override
        {
            if (parameter != nullptr) parameter->removeListener (this);
        }

        void parameterValueChanged (int, float value) override
        {
            const float previous = latest.exchange (value, std::memory_order_relaxed);
            if (applyingSandboxValue.load (std::memory_order_acquire)
                || ! (std::abs (value - previous) > 0.0f))
                return;
            // Editors normally bracket changes in a gesture. The message-thread
            // fallback supports older editors without treating audio automation
            // or repeated notifications of the same value as user edits.
            if (gestureActive.load (std::memory_order_relaxed)
                || juce::Thread::getCurrentThreadId() == messageThreadId)
                touchedSincePoll.store (true, std::memory_order_release);
        }

        void parameterGestureChanged (int, bool starting) override
        {
            if (starting && parameter != nullptr)
                gestureStart.store (parameter->getValue(), std::memory_order_relaxed);
            gestureActive.store (starting, std::memory_order_release);
        }

        juce::String nodeId;
        int paramIndex = -1;
        juce::AudioProcessorParameter* parameter = nullptr;
        juce::Thread::ThreadID messageThreadId {};
        std::atomic<float> latest { 0.0f }, gestureStart { 0.0f };
        std::atomic<bool> gestureActive { false }, touchedSincePoll { false };
        std::atomic<bool> applyingSandboxValue { false };
        bool latched = false, writingGesture = false; // message thread only
        std::uint32_t sandboxParameterRevision = 0;
        std::uint64_t sandboxGestureBeginSequence = 0, sandboxGestureEndSequence = 0;
        bool sandboxGestureActive = false;
    };

    struct PluginStateWatcher : private juce::AudioProcessorListener
    {
        explicit PluginStateWatcher (juce::AudioProcessor& owner,
                                     std::function<void()> parameterInfoCallback = {})
            : processor (&owner), onParameterInfoChanged (std::move (parameterInfoCallback))
        {
            captureBaseline(); // restored state, before subscribing to deferred notifications
            owner.addListener (this);
        }

        ~PluginStateWatcher() override
        {
            if (processor != nullptr) processor->removeListener (this);
        }

        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
        {
            // This callback may be on the audio thread: only publish an atomic.
            if (details.programChanged || details.nonParameterStateChanged)
                dirty.store (true, std::memory_order_release);
            if (details.parameterInfoChanged && onParameterInfoChanged)
                onParameterInfoChanged();
        }

        // Message thread only. A host notification is not proof of an edit:
        // some AUs deliver programChanged asynchronously after state restoration.
        bool hasStateChange()
        {
            if (! dirty.exchange (false, std::memory_order_acq_rel)) return false;
            juce::MemoryBlock observed;
            processor->getStateInformation (observed);
            const auto fingerprint = plugin_sandbox::fingerprintState (
                observed.getData(), observed.getSize());
            if (fingerprintValid && fingerprint == lastFingerprint) return false;
            // Retain a real update until the caller acknowledges it; a busy
            // sandbox worker must not lose the update between polling ticks.
            dirty.store (true, std::memory_order_release);
            return true;
        }

        void rememberState (const juce::MemoryBlock& state)
        {
            lastFingerprint = plugin_sandbox::fingerprintState (state.getData(), state.getSize());
            fingerprintValid = true;
        }

        void captureBaseline()
        {
            dirty.exchange (false, std::memory_order_acq_rel);
            juce::MemoryBlock state;
            processor->getStateInformation (state);
            rememberState (state);
        }

        juce::AudioProcessor* processor = nullptr;
        std::function<void()> onParameterInfoChanged;
        std::atomic<bool> dirty { false };
        std::uint64_t lastFingerprint = 0; // message thread only
        bool fingerprintValid = false;
        double lastFallbackPollMilliseconds = 0.0;
    };
}
