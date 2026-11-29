#pragma once
#include "../io/VocalPlaybackCache.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace dishsoap
{
    // The modal window services the UI loop. Its short-lived monitor thread
    // polls a detached job, never running file/DSP work itself; cancellation
    // therefore does not join an uninterruptible timing/decoder stage.
    class VocalExportPreparation final : public juce::ThreadWithProgressWindow
    {
    public:
        explicit VocalExportPreparation (std::vector<vocal_playback::Request> requests)
            : ThreadWithProgressWindow ("Preparing corrected vocals", true, true)
        {
            work.start ([inputs = std::move (requests)] (auto& context)
                { return vocal_playback::renderBatch (inputs, context); });
            setStatusMessage ("Preparing validated vocal audio before export...");
        }
        void run() override
        {
            while (! work.done() && ! threadShouldExit())
            {
                setProgress (work.progress());
                wait (10);
            }
            if (threadShouldExit()) work.cancel();
        }
        vocal_background::Work<vocal_playback::BatchResult> work;
    };
}
