#include <catch2/catch_test_macros.hpp>
#include "../src/audio/AudioEditorComponent.h"

TEST_CASE ("The actual cleaner Save shortcut preserves AIFF and WAV encodings", "[app-safety][editor-safety]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    for (auto format : { dishsoap::audio_document::Format::aiff, dishsoap::audio_document::Format::wav })
        for (int bits : { 16, 24, 32 })
        {
            CAPTURE ((int) format, bits);
            dishsoap::audio_document::Encoding encoding;
            encoding.format = format; encoding.bits = bits;
            encoding.floatingPoint = format == dishsoap::audio_document::Format::wav && bits == 32;
            // JUCE's AIFF writer supports 8/16/24-bit output, not 32-bit AIFF.
            // Such inputs take the explicit Save As path instead of truncation.
            if (format == dishsoap::audio_document::Format::aiff && bits == 32)
            {
                CHECK_FALSE (dishsoap::audio_document::supported (encoding));
                continue;
            }
            const juce::TemporaryFile fixture (format == dishsoap::audio_document::Format::aiff ? ".aiff" : ".wav");
            juce::AudioBuffer<float> audio (1, 4096);
            for (int i = 0; i < audio.getNumSamples(); ++i) audio.setSample (0, i, .125f);
            REQUIRE (dishsoap::audio_document::write (audio, 48000, fixture.getFile(), encoding));
            {
                // Use the real document loader and keyboard save adapter, without
                // an audio device, native file chooser, access shim or fake writer.
                dishsoap::AudioEditorComponent editor (false);
                editor.requestOpen (fixture.getFile());
                REQUIRE (editor.keyPressed (juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)));
                CHECK_FALSE (editor.hasUnsavedChanges());
            }
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (fixture.getFile()));
            REQUIRE (reader != nullptr);
            const auto saved = dishsoap::audio_document::readEncoding (*reader);
            CHECK (saved.format == encoding.format);
            CHECK (saved.bits == bits);
            CHECK (saved.floatingPoint == encoding.floatingPoint);
            CHECK (reader->lengthInSamples == 4096);
        }
}
