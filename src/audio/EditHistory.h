#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cstddef>
#include <deque>
#include <utility>
#include <cstdint>

namespace dishsoap
{
    // Snapshot undo for a destructive buffer editor: whole-buffer states,
    // capped by depth and total bytes (oldest dropped first). Simple and
    // predictable — exactly what a one-file editor needs.
    class EditHistory
    {
    public:
        void clear()
        {
            undoStack.clear();
            redoStack.clear();
            currentRevision = savedRevision = nextRevision = 0;
        }

        // Call with the CURRENT state right before applying an edit.
        void push (const juce::AudioBuffer<float>& state)
        {
            undoStack.push_back ({ juce::AudioBuffer<float> (state), currentRevision });
            redoStack.clear();
            currentRevision = ++nextRevision;
            trim();
        }

        bool canUndo() const { return ! undoStack.empty(); }
        bool canRedo() const { return ! redoStack.empty(); }
        void markSaved() noexcept { savedRevision = currentRevision; }
        bool isAtSavedState() const noexcept { return currentRevision == savedRevision; }
        std::uint64_t revision() const noexcept { return currentRevision; }

        bool undo (juce::AudioBuffer<float>& current)
        {
            if (undoStack.empty()) return false;
            redoStack.push_back ({ std::move (current), currentRevision });
            current = std::move (undoStack.back().audio);
            currentRevision = undoStack.back().revision;
            undoStack.pop_back();
            return true;
        }

        bool redo (juce::AudioBuffer<float>& current)
        {
            if (redoStack.empty()) return false;
            undoStack.push_back ({ std::move (current), currentRevision });
            current = std::move (redoStack.back().audio);
            currentRevision = redoStack.back().revision;
            redoStack.pop_back();
            return true;
        }

    private:
        struct Entry
        {
            juce::AudioBuffer<float> audio;
            std::uint64_t revision = 0;
        };
        void trim()
        {
            auto bytes = [] (const std::deque<Entry>& q)
            {
                size_t total = 0;
                for (const auto& b : q)
                    total += (size_t) b.audio.getNumChannels() * (size_t) b.audio.getNumSamples() * sizeof (float);
                return total;
            };
            while (undoStack.size() > kMaxDepth
                   || (undoStack.size() > 1 && bytes (undoStack) > kMaxBytes))
                undoStack.pop_front();
        }

        static constexpr size_t kMaxDepth = 10;
        static constexpr size_t kMaxBytes = 512u * 1024u * 1024u;   // ~512 MB

        std::deque<Entry> undoStack, redoStack;
        std::uint64_t currentRevision = 0, savedRevision = 0, nextRevision = 0;
    };
}
