#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

namespace dishsoap
{
    // Message-thread state only. Engine snapshots retain shared ownership of
    // retired processors until the audio callback has finished with them.
    struct NativeProcessorRuntime
    {
        std::shared_ptr<juce::AudioProcessor> processor;
        double sampleRate = 0.0;
        int blockSize = 0;
        bool enabled = false;
        juce::String stateBlob;

        void retireProcessor()
        {
            processor.reset();
            sampleRate = 0.0;
            blockSize = 0;
            // This cache describes the retired instance, not its replacement.
            // Keeping it would skip restoration when a power toggle preserves
            // the same saved blob, silently reverting the new DSP to defaults.
            stateBlob.clear();
        }

        void restoreSavedState (const juce::String& savedBlob)
        {
            if (processor == nullptr || savedBlob.isEmpty() || savedBlob == stateBlob)
                return;
            juce::MemoryBlock state;
            if (state.fromBase64Encoding (savedBlob) && state.getSize() > 0)
            {
                processor->setStateInformation (state.getData(), (int) state.getSize());
                stateBlob = savedBlob;
            }
        }
    };
}
