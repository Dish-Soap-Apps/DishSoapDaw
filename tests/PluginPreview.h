#pragma once
#include <catch2/catch_test_macros.hpp>
#include <juce_audio_processors/juce_audio_processors.h>

// Opt-in core-editor snapshots: foreign native VST3 wrappers can render blank.
template <typename Processor>
void savePluginPreview (Processor& processor, const juce::String& name)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);
    const auto directory = juce::File::getCurrentWorkingDirectory().getChildFile ("build/plugin-fix-review");
    REQUIRE (directory.createDirectory().wasOk());
    auto stream = directory.getChildFile (name + ".png").createOutputStream();
    REQUIRE (stream != nullptr);
    stream->setPosition (0); stream->truncate();
    REQUIRE (juce::PNGImageFormat{}.writeImageToStream (
        editor->createComponentSnapshot (editor->getLocalBounds()), *stream));
}
