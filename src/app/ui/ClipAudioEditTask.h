#pragma once

#include "../io/ClipAudioEdit.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace dishsoap
{
    // All potentially large reads, fingerprinting, DSP and file writes run on
    // this worker. The caller validates the snapshot and edits the model only
    // after runThread() returns. An empty destination means preview only.
    class ClipAudioEditTask final : public juce::ThreadWithProgressWindow
    {
    public:
        using Operation = clip_audio_edit::Operation;
        ClipAudioEditTask (clip_audio_edit::Snapshot snapshot,
                           std::shared_ptr<const LoadedSample> loaded,
                           Operation operation = {}, juce::File destination = {})
            : juce::ThreadWithProgressWindow ("Rendering clip audio...", true, false),
              captured (std::move (snapshot)), source (std::move (loaded)),
              op (std::move (operation)), file (std::move (destination)) {}

        void run() override
        {
            setProgress (-1.0);
            if (source == nullptr) { error = "The clip audio could not be loaded."; return; }
            auto result = clip_audio_edit::process (captured, *source, op, file);
            ok = result.ok();
            audio = std::move (result.audio);
            error = result.error;
        }

        clip_audio_edit::Snapshot captured;
        juce::AudioBuffer<float> audio;
        juce::String error;
        bool ok = false;

    private:
        std::shared_ptr<const LoadedSample> source;
        Operation op;
        juce::File file;
    };
}
