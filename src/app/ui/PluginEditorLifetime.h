#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

namespace dishsoap
{
    // Editors created through createEditorAndMakeActive() register with their
    // processor. Clear that registration BEFORE destruction; the same call is
    // harmless for a host-created generic editor that was never registered.
    inline void releaseHostedEditor (
        std::unique_ptr<juce::AudioProcessorEditor>& editor)
    {
        if (editor == nullptr)
            return;
        if (auto* processor = editor->getAudioProcessor())
            processor->editorBeingDeleted (editor.get());
        editor.reset();
    }
}
