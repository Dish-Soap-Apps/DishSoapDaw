#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AudioDocumentIO.h"
#include "dsp/NoiseReductionOperation.h"

using namespace dishsoap;
namespace
{
    juce::AudioBuffer<float> noiseFixture (int channels, int samples)
    {
        juce::AudioBuffer<float> audio (channels, samples);
        juce::Random random (9174);
        for (int i = 0; i < samples; ++i)
        {
            const float value = (random.nextFloat() * 2.0f - 1.0f) * 0.1f;
            for (int ch = 0; ch < channels; ++ch) audio.setSample (ch, i, ch == 1 ? -value : value);
        }
        return audio;
    }
    double energy (const juce::AudioBuffer<float>& audio)
    {
        double result = 0;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                result += (double) audio.getSample (ch, i) * audio.getSample (ch, i);
        return result;
    }
    bool identical (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples()) return false;
        if (a.getNumSamples() == 0) return true;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            if (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;
        return true;
    }
}

TEST_CASE ("Noise menu operations never broaden a short or invalid selection", "[app-safety]")
{
    const auto input = noiseFixture (2, 32768);
    for (int mode : { 1, 2 })
        for (int length : { 0, 32, 33, 256, 512, 513, 1024, 2047 })
        {
            CAPTURE (mode, length);
            audioedit::NoiseReductionOperation op { mode, 1.3f, .25, .25 + length / 32768.0 };
            CHECK (op.error (32768, 48000).isNotEmpty());
            CHECK (identical (input, op (input, 48000)));
        }
    for (int length : { 2048, 4096, 10000 })
    {
        CAPTURE (length);
        audioedit::NoiseReductionOperation op { 2, 1.3f, .25, .25 + length / 32768.0 };
        REQUIRE (op.error (32768, 48000).isEmpty());
        const auto output = op (input, 48000);
        bool outsideExact = true;
        for (int ch = 0; ch < input.getNumChannels(); ++ch)
        {
            outsideExact &= std::memcmp (output.getReadPointer (ch), input.getReadPointer (ch), 8192 * sizeof (float)) == 0;
            const auto end = 8192 + length;
            outsideExact &= std::memcmp (output.getReadPointer (ch, end), input.getReadPointer (ch, end),
                (size_t) (32768 - end) * sizeof (float)) == 0;
        }
        CHECK (outsideExact);
        CHECK (energy (audioedit::extract (output, 8192, length))
            < 0.5 * energy (audioedit::extract (input, 8192, length)));
    }
}

TEST_CASE ("Automatic denoise handles FFT and auto-learn length boundaries", "[app-safety]")
{
    for (int samples : { 0, 1, 512, 2047, 2048, 2049, 4095, 4096 })
    {
        CAPTURE (samples);
        const auto input = noiseFixture (1, samples);
        audioedit::NoiseReductionOperation op;
        const auto output = op (input, 48000);
        REQUIRE (output.getNumSamples() == samples);
        if (samples < 2048)
        {
            CHECK (op.error (samples, 48000).isNotEmpty());
            CHECK (identical (input, output));
            CHECK (audioedit::computeNoiseProfile (input).fftSize == 0);
        }
        else
        {
            CHECK (op.error (samples, 48000).isEmpty());
            CHECK (energy (output) < energy (input));
        }
    }
}

TEST_CASE ("Noise profiles do not cancel anti-phase stereo", "[app-safety]")
{
    const auto mono = noiseFixture (1, 32768), stereo = noiseFixture (2, 32768);
    const auto monoProfile = audioedit::computeNoiseProfile (mono);
    const auto stereoProfile = audioedit::computeNoiseProfile (stereo);
    REQUIRE (monoProfile.mag.size() == stereoProfile.mag.size());
    for (size_t i = 0; i < monoProfile.mag.size(); ++i)
        CHECK (stereoProfile.mag[i] == Catch::Approx (monoProfile.mag[i]).margin (1e-5));
    const auto output = audioedit::noiseReduce (stereo, stereoProfile, 1.3f);
    CHECK (energy (output) < 0.1 * energy (stereo));
    bool antiPhase = true;
    for (int i = 0; i < output.getNumSamples(); ++i)
        antiPhase &= std::abs (output.getSample (0, i) + output.getSample (1, i)) < 1e-6f;
    CHECK (antiPhase);
}

TEST_CASE ("Cleaner encoding retains supported file formats and precision", "[app-safety]")
{
    using namespace audio_document;
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    auto audio = noiseFixture (2, 4096);
    for (auto format : { Format::wav, Format::aiff, Format::flac })
        for (int bits : { 16, 24, 32 })
        {
            Encoding encoding; encoding.format = format; encoding.bits = bits;
            encoding.floatingPoint = format == Format::wav && bits == 32;
            if (! supported (encoding)) continue;
            CAPTURE ((int) format, bits);
            const juce::TemporaryFile fixture (format == Format::wav ? ".wav" : format == Format::aiff ? ".aiff" : ".flac");
            if (format == Format::wav) encoding.metadata.set (juce::WavAudioFormat::riffInfoTitle, "Kept title");
            REQUIRE (write (audio, 48000, fixture.getFile(), encoding));
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (fixture.getFile()));
            REQUIRE (reader != nullptr);
            const auto retained = readEncoding (*reader);
            CHECK (retained.format == format);
            CHECK (retained.bits == bits);
            CHECK (retained.floatingPoint == encoding.floatingPoint);
            CHECK (reader->lengthInSamples == 4096);
            if (format == Format::wav) CHECK (retained.metadata[juce::WavAudioFormat::riffInfoTitle] == "Kept title");
            reader.reset();
            audio.applyGain (.9f);
            REQUIRE (write (audio, 48000, fixture.getFile(), retained));
            reader.reset (formats.createReaderFor (fixture.getFile()));
            REQUIRE (reader != nullptr);
            CHECK (readEncoding (*reader).format == format);
            CHECK (reader->bitsPerSample == (unsigned int) bits);
            juce::AudioBuffer<float> decoded (2, 4096);
            REQUIRE (reader->read (&decoded, 0, 4096, 0, true, true));
            if (encoding.floatingPoint) CHECK (identical (audio, decoded));
        }
}

TEST_CASE ("Cleaner refuses incompatible filenames and unsupported overwrite formats", "[app-safety]")
{
    const auto audio = noiseFixture (1, 4096);
    const juce::TemporaryFile file (".aiff");
    REQUIRE (file.getFile().replaceWithText ("original"));
    audio_document::Encoding wav;
    wav.format = audio_document::Format::wav;
    CHECK_FALSE (audio_document::write (audio, 48000, file.getFile(), wav));
    CHECK (file.getFile().loadFileAsString() == "original");
    CHECK_FALSE (audio_document::canOverwrite ({}, file.getFile()));
    const auto conversion = audio_document::saveAsEncoding ({}, file.getFile().withFileExtension ("wav"));
    CHECK (conversion.format == audio_document::Format::wav);
    CHECK (conversion.bits == 24);
    CHECK (audio_document::supported (conversion));
}

TEST_CASE ("Cleaner transaction preserves the target after encoding failure", "[app-safety]")
{
    struct FailingFormat : juce::WavAudioFormat
    {
        bool failOnFinalization = false;
        struct Writer : juce::AudioFormatWriter
        {
            Writer (juce::OutputStream* stream, bool atEnd)
                : AudioFormatWriter (stream, "Fault", 48000, 1, 24), failOnFinalization (atEnd) {}
            ~Writer() override
            {
                // A genuinely rejected seek on the disposable output simulates
                // the encoder failing while it goes back to finish its header.
                if (failOnFinalization) output->setPosition (-123);
            }
            bool write (const int**, int) override
            {
                output->writeText ("incomplete replacement", false, false, nullptr);
                return failOnFinalization;
            }
            bool failOnFinalization;
        };
        std::unique_ptr<juce::AudioFormatWriter> createWriterFor (
            std::unique_ptr<juce::OutputStream>& stream, const juce::AudioFormatWriterOptions&) override
        { return std::make_unique<Writer> (stream.release(), failOnFinalization); }
    } format;
    juce::TemporaryFile fixture (".wav");
    REQUIRE (fixture.getFile().replaceWithText ("approved audio"));
    audio_document::Encoding encoding; encoding.format = audio_document::Format::wav;
    for (bool atEnd : { false, true })
    {
        CAPTURE (atEnd);
        format.failOnFinalization = atEnd;
        CHECK_FALSE (audio_document::writeWithFormat (noiseFixture (1, 4096), 48000, fixture.getFile(), encoding, format));
        CHECK (fixture.getFile().loadFileAsString() == "approved audio");
    }
}
