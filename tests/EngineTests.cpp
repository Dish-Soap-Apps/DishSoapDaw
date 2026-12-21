#include "core/LinuxRealtime.h"
#include <thread>
#include <catch2/catch_test_macros.hpp>
#include <set>
#include "effects/duck/Duck.h"
#include <catch2/catch_approx.hpp>

#include "engine/PlaybackEngine.h"
#include "engine/OutputRouting.h"
#include "engine/SimpleSynth.h"
#include "io/OfflineRender.h"
#include "io/MixExporter.h"
#include <thread>
#include "io/ExportPreset.h"
#include "io/DawProject.h"
#include "io/TakeRecorder.h"
#include "io/ClipRegionRender.h"
#include "io/AutoSampler.h"
#include "hosting/PluginHost.h"
#include "hosting/NativeProcessorRuntime.h"
#include "hosting/PluginChangeWatchers.h"
#include "ui/ShellDensity.h"
#include "ui/EditorToolbarLayout.h"
#include "ui/LauncherModelSync.h"
#include "io/AudioImport.h"
#include "ui/DisplayScale.h"
#include "ui/GuidedTourLayout.h"
#include "ui/DockPanelState.h"
#include "ui/AccessibilityText.h"
#include "core/WaveEditorAccessibility.h"
#include "core/WaveEditor.h"
#include "core/PluginBase.h"
#include "ui/theme/Tokens.h"
#include "ui/PluginEditorLayout.h"
#include "ui/PluginEditorLifetime.h"
#include "ui/FloatingWindowLayout.h"
#include "ui/StatusBanner.h"
#include "ColourContrast.h"
#include "effects/eq/Eq.h"
#include "effects/compressor/Compressor.h"
#include "effects/limiter/Limiter.h"

#include <cmath>
#include <chrono>
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>
#include <thread>
#if JUCE_LINUX
 #include <pthread.h>
 #include <sched.h>
#endif

using namespace dishsoap;
using Catch::Approx;

static void setProcessorParameter (juce::AudioProcessor& processor,
                                   const juce::String& parameterId, float value)
{
    for (auto* parameter : processor.getParameters())
        if (auto* identified = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);
            identified != nullptr && identified->paramID == parameterId)
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
            REQUIRE (ranged != nullptr);
            parameter->setValueNotifyingHost (ranged->convertTo0to1 (value));
            return;
        }
    FAIL ("Missing processor parameter: " + parameterId.toStdString());
}

TEST_CASE ("Auto-sampler plans complete key and velocity coverage", "[autosampler]")
{
    autosampler::Settings settings;
    settings.lowNote = 36;
    settings.highNote = 48;
    settings.noteStep = 6;
    settings.velocityLayers = 2;

    const auto plan = autosampler::makePlan (settings);
    REQUIRE (plan.size() == 6);
    CHECK (plan[0].rootNote == 36);
    CHECK (plan[0].lowNote == 36);
    CHECK (plan[0].highNote == 39);
    CHECK (plan[0].lowVelocity == 1);
    CHECK (plan[0].highVelocity == 63);
    CHECK (plan[1].lowVelocity == 64);
    CHECK (plan[1].highVelocity == 127);
    CHECK (plan[2].rootNote == 42);
    CHECK (plan[2].lowNote == 40);
    CHECK (plan[2].highNote == 45);
    CHECK (plan[4].rootNote == 48);
    CHECK (plan[4].lowNote == 46);
    CHECK (plan[4].highNote == 48);
}

TEST_CASE ("Auto-sampler plans include an uneven top key and reject runaway jobs",
           "[autosampler]")
{
    autosampler::Settings settings;
    settings.lowNote = 60;
    settings.highNote = 67;
    settings.noteStep = 5;
    settings.velocityLayers = 1;
    const auto plan = autosampler::makePlan (settings);
    REQUIRE (plan.size() == 3);
    CHECK (plan.back().rootNote == 67);
    CHECK (plan.back().highNote == 67);

    settings.lowNote = 0;
    settings.highNote = 127;
    settings.noteStep = 1;
    settings.velocityLayers = 2;
    CHECK (autosampler::validate (settings).failed());
    CHECK (autosampler::makePlan (settings).empty());
}

TEST_CASE ("Clip region render commits only the selected clip-level sound")
{
    constexpr double sampleRate = 1000.0;
    juce::AudioBuffer<float> source (1, 1000);
    source.clear();
    source.applyGain (1.0f);
    for (int sample = 0; sample < source.getNumSamples(); ++sample)
        source.setSample (0, sample, 1.0f);

    const std::vector<automation::Point> gain {
        { 0.0, -6.0f, 0.0f }, { 1.0, -6.0f, 0.0f }
    };
    const std::vector<automation::Point> pan {
        { 0.0, -1.0f, 0.0f }, { 1.0, -1.0f, 0.0f }
    };

    auto middle = cliprender::applyAndExtract (
        source, sampleRate, 0.25, 0.75, 0.1f,
        0.1, 0.1, (int) dsp::FadeCurve::linear, 1.0, gain, pan);

    REQUIRE (middle.getNumChannels() == 2);
    REQUIRE (middle.getNumSamples() == 500);
    const float automatedGain = juce::Decibels::decibelsToGain (-6.0f);
    CHECK (middle.getSample (0, 0) == Approx (automatedGain).margin (0.0001f));
    CHECK (middle.getSample (0, 499) == Approx (automatedGain).margin (0.0001f));
    CHECK (middle.getMagnitude (1, 0, middle.getNumSamples()) == Approx (0.0f));

    juce::AudioBuffer<float> fadedSource (1, 100);
    for (int sample = 0; sample < fadedSource.getNumSamples(); ++sample)
        fadedSource.setSample (0, sample, 1.0f);
    auto faded = cliprender::applyAndExtract (
        std::move (fadedSource), sampleRate, 0.0, 0.1, 0.5f,
        0.1, 0.0, (int) dsp::FadeCurve::linear, 0.1, {}, {});

    REQUIRE (faded.getNumChannels() == 1);
    REQUIRE (faded.getNumSamples() == 100);
    CHECK (faded.getSample (0, 0) == Approx (0.0f));
    CHECK (faded.getSample (0, 50) == Approx (0.25f).margin (0.0001f));
    CHECK (faded.getSample (0, 99) == Approx (0.495f).margin (0.0001f));

    CHECK (cliprender::applyAndExtract (
        source, sampleRate, 0.5, 0.5, 1.0f,
        0.0, 0.0, 0, 1.0, {}, {}).getNumSamples() == 0);
}

namespace
{
    class PresetValidationProcessor final : public PluginBase
    {
    public:
        PresetValidationProcessor() : PluginBase ("Preset validation", makeLayout(), false) {}
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}

        void setOpaqueValue (int value) { apvts.state.setProperty ("opaque", value, nullptr); }

        juce::Result validateCase (int testCase)
        {
            switch (testCase)
            {
                case 0: factoryPresets = { { "Init", { { "gain", 0.5f }, { "mode", 1.0f } } },
                                           { "Role: Bright", { { "gain", 0.8f } } } }; break;
                case 1: factoryPresets = { { "Init", {} }, { "init", {} } }; break;
                case 2: factoryPresets = { { "Init", { { "missing", 0.5f } } } }; break;
                case 3: factoryPresets = { { "Init", { { "gain", 2.0f } } } }; break;
                default: factoryPresets = { { "Init", { { "gain", 0.4f }, { "gain", 0.6f } } } }; break;
            }
            return validateFactoryPrograms();
        }

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
        {
            juce::AudioProcessorValueTreeState::ParameterLayout layout;
            layout.add (std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID { "gain", 1 }, "Gain", 0.0f, 1.0f, 0.5f));
            layout.add (std::make_unique<juce::AudioParameterChoice> (
                juce::ParameterID { "mode", 1 }, "Mode",
                juce::StringArray { "A", "B" }, 0));
            return layout;
        }
    };
}

TEST_CASE ("Plugin state notifications distinguish restored baselines from real edits",
           "[plugin-dirty-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    PresetValidationProcessor processor;
    processor.setOpaqueValue (7);
    PluginStateWatcher watcher (processor);
    const auto program = juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true);
    const auto opaque = juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true);
    CHECK_FALSE (watcher.hasStateChange());
    for (int deferred = 0; deferred < 3; ++deferred)
    {
        processor.updateHostDisplay (program);
        CHECK_FALSE (watcher.hasStateChange());
        CHECK_FALSE (watcher.dirty.load());
    }

    processor.setOpaqueValue (8);
    processor.updateHostDisplay (opaque);
    CHECK (watcher.hasStateChange());
    CHECK (watcher.hasStateChange()); // remains pending if the worker is busy
    watcher.captureBaseline();
    CHECK_FALSE (watcher.hasStateChange());
    processor.updateHostDisplay (opaque);
    CHECK_FALSE (watcher.hasStateChange());

    processor.getParameters()[0]->setValueNotifyingHost (0.8f);
    processor.updateHostDisplay (program);
    CHECK (watcher.hasStateChange());
    juce::MemoryBlock saved;
    processor.getStateInformation (saved);
    watcher.rememberState (saved); // project Save consumes this exact state
    processor.updateHostDisplay (program); // delayed pre-save notification
    CHECK_FALSE (watcher.hasStateChange());
    processor.setOpaqueValue (9); // a real edit immediately after Save survives
    processor.updateHostDisplay (opaque);
    CHECK (watcher.hasStateChange());
}

TEST_CASE ("Plugin parameter dirty tracking preserves genuine edits without startup echoes",
           "[plugin-dirty-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    PresetValidationProcessor processor;
    auto& parameter = *processor.getParameters()[0];
    PluginParamWatcher watcher ("test", 0, parameter);
    parameter.setValueNotifyingHost (parameter.getValue());
    CHECK_FALSE (watcher.touchedSincePoll.exchange (false));
    parameter.setValueNotifyingHost (0.6f); // unbracketed message-thread editor
    CHECK (watcher.touchedSincePoll.exchange (false));
    parameter.setValueNotifyingHost (std::nextafter (0.6f, 1.0f));
    CHECK (watcher.touchedSincePoll.exchange (false)); // even a one-ULP edit
    std::thread playback ([&] { parameter.setValueNotifyingHost (0.7f); });
    playback.join();
    CHECK_FALSE (watcher.touchedSincePoll.exchange (false));
    parameter.beginChangeGesture();
    std::thread editor ([&] { parameter.setValueNotifyingHost (0.8f); });
    editor.join();
    parameter.endChangeGesture();
    CHECK (watcher.touchedSincePoll.exchange (false));
    CHECK_FALSE (watcher.gestureActive.load());
    watcher.applyingSandboxValue.store (true);
    parameter.setValueNotifyingHost (0.9f);
    watcher.applyingSandboxValue.store (false);
    CHECK_FALSE (watcher.touchedSincePoll.exchange (false));
    CHECK (watcher.latest.load() == Catch::Approx (0.9f));
    parameter.setValueNotifyingHost (0.4f);
    CHECK (watcher.touchedSincePoll.exchange (false));
}

TEST_CASE ("Factory preset validation rejects ambiguous or unsafe banks")
{
    PresetValidationProcessor processor;
    CHECK (processor.validateCase (0).wasOk());
    CHECK (processor.validateCase (1).failed());
    CHECK (processor.validateCase (2).failed());
    CHECK (processor.validateCase (3).failed());
    CHECK (processor.validateCase (4).failed());
}

TEST_CASE ("Plugin recovery identity accepts path moves but not substitutions")
{
    juce::PluginDescription saved;
    saved.name = "Exact Synth";
    saved.manufacturerName = "Maker";
    saved.pluginFormatName = "VST3";
    saved.uniqueId = 0x12345678;
    saved.fileOrIdentifier = "/old/location/Exact Synth.vst3";

    auto relocated = saved;
    relocated.fileOrIdentifier = "/new/location/Exact Synth.vst3";
    CHECK (PluginHost::sameRecoveryIdentity (saved, relocated));

    auto other = relocated;
    other.uniqueId = 0x12345679;
    CHECK_FALSE (PluginHost::sameRecoveryIdentity (saved, other));
    other = relocated;
    other.manufacturerName = "Different Maker";
    CHECK_FALSE (PluginHost::sameRecoveryIdentity (saved, other));
    other = relocated;
    other.pluginFormatName = "AudioUnit";
    CHECK_FALSE (PluginHost::sameRecoveryIdentity (saved, other));
}

TEST_CASE ("Packaged plugin discovery stays relative to the application")
{
    const auto packageRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("DishSoap-package-path-test");
    const auto application = packageRoot.getChildFile ("Dish Soap");
    CHECK (PluginHost::bundledPluginFolderForApplication (application)
           == packageRoot.getChildFile ("VST3"));

    const auto relocatedRoot = packageRoot.getSiblingFile ("Portable DishSoap");
    CHECK (PluginHost::bundledPluginFolderForApplication (
               relocatedRoot.getChildFile ("Dish Soap"))
           == relocatedRoot.getChildFile ("VST3"));
}

TEST_CASE ("Bundled plugin cache follows a relocated package and drops path duplicates")
{
    struct TemporaryPackage
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-plugin-cache", {}, false);
        ~TemporaryPackage() { root.deleteRecursively(); }
    } package;
    const auto bundled = package.root.getChildFile ("VST3");
    const auto currentDuck = bundled.getChildFile ("Dish Soap Duck.vst3");
    REQUIRE (currentDuck.createDirectory().wasOk());

    // Where earlier launches found the Duck: an old AppImage mount on Linux, a
    // moved download elsewhere. Made from a real folder so the paths are
    // absolute on every system (Windows does not count "/tmp/..." as absolute).
    const auto earlierPackage = [&] (const char* mount)
    {
        return package.root.getSiblingFile (mount).getChildFile ("usr").getChildFile ("bin")
            .getChildFile ("VST3").getChildFile ("Dish Soap Duck.vst3").getFullPathName();
    };

    juce::PluginDescription staleDuck;
    staleDuck.name = "Dish Soap Duck";
    staleDuck.manufacturerName = "Dish Soap";
    staleDuck.pluginFormatName = "VST3";
    staleDuck.uniqueId = 0x4455434b;
    staleDuck.fileOrIdentifier = earlierPackage (".mount_DishOld");

    auto duplicateDuck = staleDuck;
    duplicateDuck.fileOrIdentifier = earlierPackage (".mount_DishNew");

    juce::PluginDescription thirdParty;
    thirdParty.name = "Outside Compressor";
    thirdParty.manufacturerName = "Outside Vendor";
    thirdParty.pluginFormatName = "VST3";
    thirdParty.uniqueId = 0x12345678;
    thirdParty.fileOrIdentifier = "/opt/plugins/Outside Compressor.vst3";

    juce::Array<juce::PluginDescription> cached { staleDuck, duplicateDuck, thirdParty };
    const auto reconciled = PluginHost::reconcileBundledPluginDescriptions (cached, bundled);

    REQUIRE (reconciled.size() == 2);
    CHECK (PluginHost::relocateBundledPluginPath (staleDuck.fileOrIdentifier, bundled)
           == currentDuck.getFullPathName());
    CHECK (reconciled[0].fileOrIdentifier == currentDuck.getFullPathName());
    CHECK (reconciled[0].name == staleDuck.name);
    CHECK (reconciled[1].fileOrIdentifier == thirdParty.fileOrIdentifier);
}

TEST_CASE ("Startup notices bundled plug-ins the list has never scanned")
{
    struct TemporaryPackage
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-unlisted-bundles", {}, false);
        ~TemporaryPackage() { root.deleteRecursively(); }
    } package;
    const auto bundled = package.root.getChildFile ("VST3");
    const auto duck  = bundled.getChildFile ("Dish Soap Duck.vst3");
    const auto drone = bundled.getChildFile ("Dish Soap Drone Machine.vst3");
    REQUIRE (duck.createDirectory().wasOk());

    juce::KnownPluginList list;
    CHECK (PluginHost::hasUnlistedBundledPlugins (list, bundled));

    juce::PluginDescription listedDuck;
    listedDuck.name = "Dish Soap Duck";
    listedDuck.manufacturerName = "Dish Soap";
    listedDuck.pluginFormatName = "VST3";
    listedDuck.uniqueId = 0x4455434b;
    listedDuck.fileOrIdentifier = duck.getFullPathName();
    list.addType (listedDuck);
    CHECK_FALSE (PluginHost::hasUnlistedBundledPlugins (list, bundled));

    // An update ships a plug-in the list has never seen.
    REQUIRE (drone.createDirectory().wasOk());
    CHECK (PluginHost::hasUnlistedBundledPlugins (list, bundled));

    // One that crashed the scanner stays quarantined, not rescanned each launch.
    list.addToBlacklist (drone.getFullPathName());
    CHECK_FALSE (PluginHost::hasUnlistedBundledPlugins (list, bundled));

    // No folder beside the app (a build without its plug-ins): nothing to do.
    CHECK_FALSE (PluginHost::hasUnlistedBundledPlugins (list, package.root.getChildFile ("missing")));
}

TEST_CASE ("A silent stem is left out only for a track without clips and never hides an older file", "[export]")
{
    juce::AudioBuffer<float> silent (2, 4800), quiet (2, 4800), rightOnly (2, 4800);
    silent.clear();
    quiet.clear();
    rightOnly.clear();
    for (int channel = 0; channel < 2; ++channel)
        silent.setSample (channel, 100, 1.0e-6f);   // -120 dB: a decaying tail, not music
    quiet.setSample (0, 4799, juce::Decibels::decibelsToGain (-80.0f));
    rightOnly.setSample (1, 2400, 0.5f);

    const juce::TemporaryFile output (".wav");
    const auto file = output.getFile();
    REQUIRE_FALSE (file.existsAsFile());
    CHECK (leaveOutStem (true, silent, file));
    CHECK_FALSE (leaveOutStem (true, quiet, file));
    CHECK_FALSE (leaveOutStem (true, rightOnly, file));
    // A track with clips always gets its file, so a muted part stays lined up.
    CHECK_FALSE (leaveOutStem (false, silent, file));

    // A stem from an earlier export must be replaced, not left behind.
    REQUIRE (file.replaceWithText ("an older stem"));
    CHECK_FALSE (leaveOutStem (true, silent, file));
}

TEST_CASE ("Export presets round-trip and sanitize malformed settings", "[export]")
{
    ExportPreset master;
    master.name = "Streaming Master";
    master.params.ogg = true;
    master.params.oggQuality = 10;
    master.params.normalize = true;
    master.params.outRate = 48000.0;
    master.params.tail = TailMode::autoDetect;
    master.params.companion = 2;

    ExportPreset stems;
    stems.name = "Archive Stems";
    stems.forStems = true;
    stems.params.flac = true;
    stems.params.bitDepth = 24;
    stems.params.dither = 2;
    stems.params.stemGroup = 2;
    stems.params.stemNameTemplate = "{project} - {index} - {track} ({kind})";

    const auto restored = deserializeExportPresets (
        serializeExportPresets ({ master, stems }));
    REQUIRE (restored.size() == 2);
    CHECK (restored[0].name == "Streaming Master");
    CHECK (restored[0].params.ogg);
    CHECK (restored[0].params.oggQuality == 10);
    CHECK (restored[0].params.normalize);
    CHECK (restored[0].params.outRate == Approx (48000.0));
    CHECK (restored[0].params.companion == 2);
    CHECK (restored[1].forStems);
    CHECK (restored[1].params.flac);
    CHECK (restored[1].params.stemGroup == 2);
    CHECK (restored[1].params.stemNameTemplate == "{project} - {index} - {track} ({kind})");

    const auto stemName = formatStemName ("{project} - {index} - {track} ({kind})",
                                          "Album", "Drum/Bus", "Bus", 3);
    CHECK (stemName.contains ("Album - 03"));
    CHECK (stemName.contains ("(Bus)"));
    CHECK_FALSE (stemName.containsChar ('/'));

    const auto malformed = deserializeExportPresets (
        "<ExportPresets><Preset name='Safe' bits='32' dither='9' rate='12345' "
        "companion='8' flac='1' ogg='1' tail='7' stemGroup='9' stemName=''/></ExportPresets>");
    REQUIRE (malformed.size() == 1);
    CHECK (malformed[0].params.bitDepth == 24);
    CHECK (malformed[0].params.dither == 2);
    CHECK (malformed[0].params.outRate == Approx (0.0));
    CHECK (malformed[0].params.companion == 4);
    CHECK (malformed[0].params.flac);
    CHECK_FALSE (malformed[0].params.ogg);
    CHECK (malformed[0].params.tail == TailMode::none);
    CHECK (malformed[0].params.stemGroup == 2);
    CHECK (malformed[0].params.stemNameTemplate == "{index} {track}");
    CHECK (deserializeExportPresets ("not xml").empty());

    // Round-trip 32-bit float WAV, AIFF, MP3, and LUFS normalization presets.
    ExportPreset wav32;
    wav32.name = "Mastering Float";
    wav32.params.bitDepth = 32;
    wav32.params.normalize = true;
    wav32.params.normalizeMode = NormalizeMode::lufs;
    wav32.params.targetLufs = -16.0;
    wav32.params.truePeakCeilingDb = -1.5;
    wav32.params.companion = 4;

    ExportPreset aiffPreset;
    aiffPreset.name = "Studio AIFF";
    aiffPreset.params.aiff = true;
    aiffPreset.params.bitDepth = 24;

    ExportPreset mp3Preset;
    mp3Preset.name = "Client MP3";
    mp3Preset.params.mp3 = true;
    mp3Preset.params.mp3Kbps = 192;

    const auto roundTripped = deserializeExportPresets (
        serializeExportPresets ({ wav32, aiffPreset, mp3Preset }));
    REQUIRE (roundTripped.size() == 3);
    CHECK (roundTripped[0].params.bitDepth == 32);
    CHECK (roundTripped[0].params.normalizeMode == NormalizeMode::lufs);
    CHECK (roundTripped[0].params.targetLufs == Approx (-16.0));
    CHECK (roundTripped[0].params.truePeakCeilingDb == Approx (-1.5));
    CHECK (roundTripped[0].params.companion == 4);
    CHECK (roundTripped[1].params.aiff);
    CHECK (roundTripped[1].params.bitDepth == 24);
    CHECK (roundTripped[2].params.mp3);
    CHECK (roundTripped[2].params.mp3Kbps == 192);
}

TEST_CASE ("Offline export writes 32-bit float WAV, AIFF, optional MP3, and normalizes to LUFS", "[export]")
{
    constexpr double sr = 48000.0;
    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("dishsoap-batch-a-export", {}, true);
    REQUIRE (tempDir.createDirectory().wasOk());
    struct DirCleanup { juce::File d; ~DirCleanup() { d.deleteRecursively(); } } cleanup { tempDir };

    // 1) 32-bit float WAV preserves >0 dBFS peaks without integer clipping.
    {
        juce::AudioBuffer<float> hot (2, 4800);
        for (int i = 0; i < hot.getNumSamples(); ++i)
        {
            const float s = 1.4f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) sr);
            hot.setSample (0, i, s);
            hot.setSample (1, i, -s);
        }
        const auto f = tempDir.getChildFile ("master_float.wav");
        REQUIRE (writeWav (hot, sr, f, 32, 0, { "Title", "Artist", "USRC17607839" }));

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (f.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        CHECK (reader->bitsPerSample == 32);
        CHECK (reader->usesFloatingPointData);
        juce::AudioBuffer<float> decoded (2, (int) reader->lengthInSamples);
        REQUIRE (reader->read (&decoded, 0, decoded.getNumSamples(), 0, true, true));
        CHECK (decoded.getMagnitude (0, 0, decoded.getNumSamples()) == Approx (1.4f).margin (1.0e-4f));
    }

    // 2) AIFF 24-bit and 16-bit write and decode cleanly.
    for (int bits : { 16, 24 })
    {
        juce::AudioBuffer<float> tone (2, 4800);
        for (int i = 0; i < tone.getNumSamples(); ++i)
        {
            const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 997.0f * (float) i / (float) sr);
            tone.setSample (0, i, s);
            tone.setSample (1, i, s);
        }
        const auto f = tempDir.getChildFile ("master_" + juce::String (bits) + ".aiff");
        REQUIRE (writeAiff (tone, sr, f, bits, 1));

        juce::AiffAudioFormat aiff;
        std::unique_ptr<juce::AudioFormatReader> reader (aiff.createReaderFor (f.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        CHECK ((int) reader->bitsPerSample == bits);
        CHECK (reader->sampleRate == Approx (sr));
        juce::AudioBuffer<float> decoded (2, (int) reader->lengthInSamples);
        REQUIRE (reader->read (&decoded, 0, decoded.getNumSamples(), 0, true, true));
        CHECK (decoded.getMagnitude (0, 0, decoded.getNumSamples()) == Approx (0.5f).margin (0.002f));
    }

    // 3) Optional MP3 via system lame/ffmpeg when available.
    if (isMp3ExportAvailable())
    {
        juce::AudioBuffer<float> tone (2, (int) sr);
        for (int i = 0; i < tone.getNumSamples(); ++i)
        {
            const float s = 0.25f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) sr);
            tone.setSample (0, i, s);
            tone.setSample (1, i, s);
        }
        const auto mp3File = tempDir.getChildFile ("client.mp3");
        REQUIRE (writeMp3 (tone, sr, mp3File, 320, { "Demo Mix", "Dish Soap", "USRC17607839" }));
        CHECK (mp3File.existsAsFile());
        CHECK (mp3File.getSize() > 8000);
    }

    // 4) BS.1770 LUFS normalization hits target when headroom allows, and clamps to ceiling otherwise.
    {
        auto makeTone = [] (float amp, int samples)
        {
            juce::AudioBuffer<float> b (2, samples);
            for (int i = 0; i < samples; ++i)
            {
                const float s = amp * std::sin (2.0f * juce::MathConstants<float>::pi * 997.0f * (float) i / (float) sr);
                b.setSample (0, i, s);
                b.setSample (1, i, s);
            }
            return b;
        };

        // Quiet -20 LUFS tone -> normalized cleanly to -14 LUFS.
        auto quiet = makeTone (0.1f, (int) (sr * 3.0));
        applyDeliveryNormalization (quiet, sr, NormalizeMode::lufs, -14.0, -1.0);
        CHECK (integratedLoudnessDb (quiet, sr) == Approx (-14.0).margin (0.15));
        CHECK (truePeakDb (quiet) <= -1.0 + 0.05);

        // Loud tone -> attenuated cleanly down to -14 LUFS.
        auto loud = makeTone (0.5f, (int) (sr * 3.0));
        applyDeliveryNormalization (loud, sr, NormalizeMode::lufs, -14.0, -1.0);
        CHECK (integratedLoudnessDb (loud, sr) == Approx (-14.0).margin (0.15));

        // High crest factor (quiet body + loud transient) -> ceiling clamp stops peak at -1.0 dBTP.
        auto spiky = makeTone (0.03f, (int) (sr * 3.0));
        spiky.setSample (0, 24000, 0.7f);
        spiky.setSample (1, 24000, 0.7f);
        applyDeliveryNormalization (spiky, sr, NormalizeMode::lufs, -14.0, -1.0);
        CHECK (truePeakDb (spiky) == Approx (-1.0).margin (0.15));
    }
}

TEST_CASE ("Real-time hardware bounce plans latency and tails in device samples",
           "[export][hardware]")
{
    const auto automatic = planRealtimeBounce (12.5, 48000.0,
                                                TailMode::autoDetect, 0.0125);
    CHECK (automatic.contentSamples == 600000);
    CHECK (automatic.tailLimitSamples == 1440000);
    CHECK (automatic.latencySkipSamples == 600);

    const auto fixed = planRealtimeBounce (2.0, 44100.0,
                                            TailMode::fixedThree, -0.1);
    CHECK (fixed.contentSamples == 88200);
    CHECK (fixed.tailLimitSamples == 132300);
    CHECK (fixed.latencySkipSamples == 0);

    const auto exact = planRealtimeBounce (0.0, 48000.0,
                                            TailMode::none, 0.0);
    CHECK (exact.contentSamples == 1);
    CHECK (exact.tailLimitSamples == 0);
}

TEST_CASE ("Export queue plans only pending mix and stem render passes", "[export][queue]")
{
    ExportQueueTask mix;
    mix.kind = ExportQueueKind::mix;
    mix.contentSeconds = 10.0;

    ExportQueueTask stems;
    stems.kind = ExportQueueKind::stems;
    stems.contentSeconds = 7.5;
    stems.stems = { { 0, juce::File() }, { 1, juce::File() }, { 2, juce::File() } };

    ExportQueueTask done;
    done.kind = ExportQueueKind::mix;
    done.contentSeconds = 99.0;
    done.status = ExportQueueStatus::complete;

    const auto plan = planExportQueue ({ mix, stems, done });
    CHECK (mix.renderPasses() == 1);
    CHECK (stems.renderPasses() == 3);
    CHECK (plan.pendingJobs == 2);
    CHECK (plan.renderPasses == 4);
    CHECK (plan.sourceSeconds == Approx (32.5));
}

TEST_CASE ("The playhead cap fits inside every ruler that draws one", "[ui][playhead]")
{
    // The cap is anchored directly above the stem, so it paints upward into the
    // surface's ruler. If a ruler were shorter than the cap, the marker would
    // spill above the surface and be clipped - the first version of this drew
    // the cap at the TOP of the ruler instead, which left a 36px gap between it
    // and the stem on the arrangement.
    const float cap = theme::chrome::playheadCapHeight();
    CHECK (cap > 0.0f);

    struct Surface { const char* name; float rulerHeight; };
    for (const auto& surface : {
             Surface { "arrangement", 26.0f + 22.0f },   // timing ruler + chord lane
             Surface { "piano roll",  18.0f },
             Surface { "drum grid",   18.0f },
             Surface { "score",       32.0f } })
    {
        INFO (surface.name);
        CHECK (surface.rulerHeight >= cap);
    }
}

TEST_CASE ("MIDI editor toolbar wraps and overflows instead of vanishing", "[ui][editor][toolbar]")
{
    using namespace dishsoap::editor_toolbar;

    // A representative piano-mode header: segmented/combo controls are fixed
    // at rank 0. Buttons may overflow, with the core draw/snap actions leaving
    // only after the less frequently used tools.
    const std::vector<Item> items {
        { 1, 138, 0 }, { 2, 34, 1 }, { 3, 34, 1 }, { 4, 34, 1 }, { 5, 78, 0 },
        { 6, 76, 1 }, { 7, 58, 0 }, { 8, 88, 0 }, { 9, 80, 2 },
        { 10, 56, 4 }, { 11, 62, 4 }, { 12, 44, 5 }, { 13, 44, 5 },
    };

    auto totalWidth = [&] { int t = 0; for (auto& i : items) t += i.width; return t; };

    SECTION ("everything fits on one row when there is room")
    {
        const auto plan = planToolbar (items, totalWidth() + 400, 74, 90, 220, 2);
        CHECK (plan.rowCount() == 1);
        CHECK (plan.overflow.empty());
        CHECK (plan.rows.front().size() == items.size());
        CHECK (plan.nameWidth == 220);
    }

    SECTION ("a narrow header wraps to a second row before dropping anything")
    {
        const auto plan = planToolbar (items, totalWidth() / 2 + 120, 74, 90, 220, 2);
        CHECK (plan.rowCount() == 2);
        CHECK (plan.overflow.empty());
        std::size_t placed = 0;
        for (const auto& row : plan.rows) placed += row.size();
        CHECK (placed == items.size());
    }

    SECTION ("the least important controls overflow, never the essentials")
    {
        const auto plan = planToolbar (items, 300, 74, 90, 220, 2);
        REQUIRE_FALSE (plan.overflow.empty());
        // Segmented/combo controls must never reach the menu.
        for (int id : plan.overflow)
        {
            const auto found = std::find_if (items.begin(), items.end(),
                [id] (const Item& i) { return i.id == id; });
            REQUIRE (found != items.end());
            CHECK (found->rank >= minimumOverflowRank);
        }
        // Highest rank goes first: the octave pair before the generators.
        CHECK (std::find (plan.overflow.begin(), plan.overflow.end(), 13) != plan.overflow.end());
        CHECK (std::find (plan.overflow.begin(), plan.overflow.end(), 12) != plan.overflow.end());
    }

    SECTION ("no control is ever both placed and overflowed, and none is lost")
    {
        for (int width : { 400, 640, 900, 1400, 2000 })
        {
            const auto plan = planToolbar (items, width, 74, 90, 220, 2);
            INFO ("width " << width);
            std::vector<int> seen;
            for (const auto& row : plan.rows)
                for (int id : row) seen.push_back (id);
            for (int id : plan.overflow) seen.push_back (id);
            std::sort (seen.begin(), seen.end());
            CHECK (std::adjacent_find (seen.begin(), seen.end()) == seen.end());
            CHECK (seen.size() == items.size());
            CHECK (plan.rowCount() >= 1);
            CHECK (plan.rowCount() <= 2);
            CHECK (plan.nameWidth >= 90);
        }
    }

    SECTION ("the minimum dock width never overlaps the grid selector")
    {
        constexpr int available = 270;
        constexpr int overflowWidth = 74;
        const auto plan = planToolbar (items, available, overflowWidth, 0, 220, 3);
        REQUIRE (plan.rowCount() <= 3);

        // Account for the painted name and More button on row zero, then prove
        // that every planned control fits inside its row instead of receiving
        // a zero-width rectangle behind the grid division combo.
        for (int rowIndex = 0; rowIndex < plan.rowCount(); ++rowIndex)
        {
            int used = rowIndex == 0
                ? plan.nameWidth + (plan.overflow.empty() ? 0 : overflowWidth)
                : 0;
            for (int id : plan.rows[(std::size_t) rowIndex])
            {
                const auto found = std::find_if (items.begin(), items.end(),
                    [id] (const Item& item) { return item.id == id; });
                REQUIRE (found != items.end());
                used += found->width;
            }
            CHECK (used <= available);
        }

        std::vector<int> inBar;
        for (const auto& row : plan.rows)
            for (int id : row) inBar.push_back (id);
        for (const auto& item : items)
            if (item.rank == 0)
                CHECK (std::find (inBar.begin(), inBar.end(), item.id) != inBar.end());
    }
}

TEST_CASE ("Dumpster refreshes when a loaded project replaces its model containers",
           "[ui][launcher][persistence]")
{
    juce::ValueTree project (ids::Project);
    juce::ValueTree tracks (ids::Tracks);
    juce::ValueTree track (ids::Track);
    juce::ValueTree launcher (ids::ClipLauncher);
    juce::ValueTree slot (ids::LauncherSlot);
    juce::ValueTree markers (ids::Markers);

    CHECK (launcher_model_sync::needsRebuild (tracks, track));
    CHECK (launcher_model_sync::needsRebuild (launcher, slot));

    // ProjectModel::loadFrom replaces complete top-level nodes. These are the
    // two notifications the old listener ignored, leaving cached track ids
    // from the previously open project and making saved slots look missing.
    CHECK (launcher_model_sync::needsRebuild (project, tracks));
    CHECK (launcher_model_sync::needsRebuild (project, launcher));
    CHECK_FALSE (launcher_model_sync::needsRebuild (project, markers));
}

TEST_CASE ("Shell density is one comfortable set for everyone", "[ui][shell]")
{
    // There is no longer a mode that trades legibility for density, so the one
    // set must stay at the comfortable values rather than drifting compact.
    constexpr auto density = shellDensity();

    CHECK (density.timelineScale == Approx (1.0f));
    CHECK (density.mixerStripWidth >= 108);
    CHECK (density.automationLaneHeight >= 52);
    CHECK (density.takeLaneHeight >= 28);
}

TEST_CASE ("Display backing scale stays independent from interface zoom", "[ui][hidpi]")
{
    CHECK (nativeBackingScale (2.0, 1.0) == Approx (2.0));
    CHECK (nativeBackingScale (2.5, 1.25) == Approx (2.0));
    CHECK (nativeBackingScale (1.5, 1.5) == Approx (1.0));
    CHECK (nativeBackingScale (2.0, 0.0) == Approx (2.0));

    const auto retina = displayScaleSummary (2.0, 3024, 1964);
    CHECK (retina.contains ("HiDPI 2.0x"));
    CHECK (retina.contains ("3024 x 1964"));
    CHECK (displayScaleSummary (1.0, 1920, 1080).contains ("Standard DPI 1.0x"));
}

using test::contrastRatio;

TEST_CASE ("Every interface theme preserves its surface contract and text contrast",
           "[ui][theme]")
{
    theme::setColourSafe (false);
    for (const auto id : { theme::ThemeId::graphite, theme::ThemeId::paper, theme::ThemeId::contrast })
    {
        theme::applyTheme (id);
        CHECK (! theme::chrome::glossy());
        CHECK (contrastRatio (theme::colour::text, theme::colour::surface) >= 4.5f);
        CHECK (contrastRatio (theme::colour::dim, theme::colour::surface) >= 3.0f);
        CHECK (contrastRatio (theme::colour::accentInk, theme::colour::accent) >= 4.5f);
    }

    theme::setColourSafe (true);
    CHECK (theme::colour::rec != theme::colour::good);
    CHECK (theme::colour::warning != theme::colour::good);

    // Leave process-global tokens in their normal test default for later cases.
    theme::setColourSafe (false);
    theme::applyTheme (theme::ThemeId::graphite);
}

TEST_CASE ("A status banner's message stays readable on its fill in every theme",
           "[ui][theme]")
{
    // The Plugin Manager's "59 plugins available" row in Paper was dark text on
    // a near-black slab: the banner's drop shadow was given a fixed 72% alpha,
    // which turned Paper's faint shadow token into an opaque dark fill under
    // the banner's light tint.
    juce::ScopedJuceInitialiser_GUI initialise;
    using Tone = StatusBanner::Tone;

    theme::setColourSafe (false);
    for (const auto id : { theme::ThemeId::graphite, theme::ThemeId::paper, theme::ThemeId::contrast })
    {
        theme::applyTheme (id);
        for (const auto tone : { Tone::neutral, Tone::info, Tone::success,
                                 Tone::warning, Tone::error, Tone::busy })
        {
            StatusBanner banner;
            banner.setStatus ("59 plugins available", tone);
            banner.setBounds (0, 0, 400, 26);

            juce::Image image (juce::Image::ARGB, banner.getWidth(), banner.getHeight(), true);
            {
                juce::Graphics g (image);
                g.fillAll (theme::colour::surface);   // the panel the banner sits on
                banner.paintEntireComponent (g, false);
            }

            auto* message = dynamic_cast<juce::Label*> (banner.getChildComponent (0));
            REQUIRE (message != nullptr);

            // Clear of the icon, the accent bar and the short message.
            const auto fill = image.getPixelAt (300, banner.getHeight() / 2);
            const auto ink  = fill.overlaidWith (message->findColour (juce::Label::textColourId));

            INFO ("theme " << (int) id << ", tone " << (int) tone
                  << ", fill #" << fill.toDisplayString (false));
            CHECK (contrastRatio (ink, fill) >= 4.5f);
        }
    }

    theme::applyTheme (theme::ThemeId::graphite);
}

TEST_CASE ("Retired theme ids read back as a shipping theme", "[ui][theme]")
{
    using theme::ThemeId;
    const auto canonical = [] (ThemeId id) { return static_cast<ThemeId> (theme::canonicalThemeId ((int) id)); };
    CHECK (canonical (ThemeId::indigo)   == ThemeId::graphite);
    CHECK (canonical (ThemeId::ember)    == ThemeId::graphite);
    CHECK (canonical (ThemeId::midnight) == ThemeId::graphite);
    CHECK (canonical (ThemeId::daylight) == ThemeId::paper);
    CHECK (canonical (ThemeId::aqua)     == ThemeId::paper);
    CHECK (canonical (ThemeId::contrast) == ThemeId::contrast);
    CHECK (canonical (ThemeId::graphite) == ThemeId::graphite);
    CHECK (canonical (ThemeId::paper)    == ThemeId::paper);
    CHECK (theme::canonicalThemeId (-1) == (int) ThemeId::graphite);
    CHECK (theme::canonicalThemeId (99) == (int) ThemeId::graphite);

    theme::applyTheme (ThemeId::aqua);
    CHECK (theme::activeTheme == ThemeId::paper);
    CHECK (theme::colour::bg == theme::palettes::paper.bg);
    theme::applyTheme (ThemeId::graphite);
}

TEST_CASE ("Third-party plugin editor frames preserve native size until scrolling is needed",
           "[ui][plugin-window]")
{
    const auto normal = planPluginEditorFrame (640, 420, 56, 1200, 800);
    CHECK (normal.width == 640);
    CHECK (normal.height == 476);
    CHECK_FALSE (normal.scrollsHorizontally);
    CHECK_FALSE (normal.scrollsVertically);

    const auto oversized = planPluginEditorFrame (1800, 1200, 84, 1000, 700);
    CHECK (oversized.width == 1000);
    CHECK (oversized.height == 700);
    CHECK (oversized.scrollsHorizontally);
    CHECK (oversized.scrollsVertically);

    const auto tiny = planPluginEditorFrame (0, 0, 56, 200, 100);
    CHECK (tiny.width == 260);
    CHECK (tiny.height == 146);
}

TEST_CASE ("Open floating panels keep their close control inside scaled host bounds",
           "[ui][floating-window]")
{
    juce::Rectangle<int> panel (310, 100, 660, 552);
    const juce::Point<int> preferredSize (660, 552);

    for (const double scale : { 1.0, 1.25, 1.5, 0.8 })
        for (const auto physical : { juce::Point<int> (1280, 720), juce::Point<int> (820, 520) })
        {
            const juce::Rectangle<int> host (0, 0, (int) (physical.x / scale),
                                                   (int) (physical.y / scale));
            panel = fitFloatingPanel (panel, preferredSize, host);
            CHECK (host.reduced (24).contains (panel));
            CHECK (panel.getHeight() > 32);
            CHECK (panel.getWidth() <= preferredSize.x);
            CHECK (panel.getHeight() <= preferredSize.y);
        }

    panel = fitFloatingPanel (panel, preferredSize, { 0, 0, 1280, 720 });
    CHECK (panel.getWidth() == 660);
    CHECK (panel.getHeight() == 552);
    CHECK (fitFloatingPanel (panel, preferredSize, {}).isEmpty());
}

TEST_CASE ("Floating panels open below the top bar and beside the rail",
           "[ui][floating-window]")
{
    // MainComponent's top bar and the rail down its left edge (the main menu,
    // Arrange / Mix / Edit, Sounds / Devices and Keys).
    constexpr int barsBottom = dishsoap::theme::metrics::topBar;
    constexpr int railRight  = dishsoap::theme::metrics::rail;

    // Preferred sizes, title bar included: Plugin manager, Welcome, Keyboard
    // shortcuts, Audio Settings and the Tuner.
    const juce::Point<int> panels[] { { 620, 572 }, { 560, 462 }, { 560, 592 },
                                      { 500, 896 }, { 360, 292 } };

    for (const double scale : { 1.0, 1.25, 1.5, 0.8 })
        for (const auto physical : { juce::Point<int> (1280, 720), juce::Point<int> (900, 560),
                                     juce::Point<int> (1920, 1080) })
        {
            const juce::Rectangle<int> host (0, 0, (int) (physical.x / scale),
                                                   (int) (physical.y / scale));
            const auto workspace = host.withTrimmedTop (barsBottom).withTrimmedLeft (railRight);
            for (const auto preferred : panels)
            {
                const auto placed = placeFloatingPanel (preferred, workspace);
                INFO ("window " << host.toString() << ", panel " << preferred.toString()
                      << " placed at " << placed.toString());

                // Clear of the bars, so the panel never cuts through their controls.
                CHECK (workspace.contains (placed));
                CHECK (placed.getY() > barsBottom);
                CHECK (placed.getX() > railRight);
                CHECK (placed.getHeight() > 32);   // more than its title bar
                CHECK (placed.getWidth() <= preferred.x);
                CHECK (placed.getHeight() <= preferred.y);
                CHECK (std::abs (placed.getCentreX() - workspace.getCentreX()) <= 1);
                CHECK (std::abs (placed.getCentreY() - workspace.getCentreY()) <= 1);

                // A panel with room for it opens at full size.
                const auto room = workspace.reduced (24);
                if (room.getWidth() >= preferred.x && room.getHeight() >= preferred.y)
                    CHECK ((placed.getWidth() == preferred.x && placed.getHeight() == preferred.y));
            }
        }

    // At the default window size the Plugin manager opens whole, centred in the
    // area below the top bar and right of the rail.
    CHECK (placeFloatingPanel ({ 620, 572 },
                               juce::Rectangle<int> (0, 0, 1280, 720)
                                   .withTrimmedTop (barsBottom).withTrimmedLeft (railRight))
           == juce::Rectangle<int> (362, 102, 620, 572));
}

TEST_CASE ("Guided-tour cards stay on-screen and avoid their target when space permits",
           "[ui][tour]")
{
    CHECK (guidedTourCardBounds ({}, {}).isEmpty());

    const juce::Rectangle<int> viewport (0, 0, 1280, 720);
    const juce::Rectangle<int> topTarget (420, 20, 420, 56);
    const auto below = guidedTourCardBounds (viewport, topTarget);
    CHECK (viewport.contains (below));
    CHECK_FALSE (below.intersects (topTarget));
    CHECK (below.getY() > topTarget.getBottom());

    const juce::Rectangle<int> bottomTarget (350, 650, 580, 40);
    const auto above = guidedTourCardBounds (viewport, bottomTarget);
    CHECK (viewport.contains (above));
    CHECK_FALSE (above.intersects (bottomTarget));
    CHECK (above.getBottom() < bottomTarget.getY());

    const auto tiny = guidedTourCardBounds ({ 0, 0, 240, 160 }, { 0, 0, 240, 160 });
    CHECK (juce::Rectangle<int> (0, 0, 240, 160).contains (tiny));
}

TEST_CASE ("Detached dock panels fall back to whatever is still docked",
           "[ui][shell][detach]")
{
    std::array<bool, 3> attached { false, false, false };
    CHECK (chooseDockedPanel (attached, 1) == 1);

    std::array<bool, 3> mixerDetached { true, false, false };
    CHECK (chooseDockedPanel (mixerDetached, 0) == 1);

    // The Dumpster is a normal panel now: with the Mixer and MIDI editor both
    // detached it is the fallback, where it used to leave the dock empty.
    std::array<bool, 3> coreDetached { true, true, false };
    CHECK (chooseDockedPanel (coreDetached, 0) == 2);

    std::array<bool, 3> allDetached { true, true, true };
    CHECK (chooseDockedPanel (allDetached, 0) == -1);

    for (int i = 0; i < 3; ++i)
        CHECK (dockPanelIsAvailable (i));
    CHECK_FALSE (dockPanelIsAvailable (-1));
    CHECK_FALSE (dockPanelIsAvailable (3));
}

TEST_CASE ("Launcher accessibility text names the cell, content, and playback state",
           "[ui][accessibility]")
{
    CHECK (launcherCellAccessibilityText ("Drums", 1, "Verse", false, true, false)
           == "Drums, scene 2, Verse, playing");
    CHECK (launcherCellAccessibilityText ("Bass", 0, "Hook", false, false, true)
           == "Bass, scene 1, Hook, queued");
    CHECK (launcherCellAccessibilityText ("Keys", 3, {}, true, false, false)
           == "Keys, scene 4, empty MIDI cell; activate to create a clip");
    CHECK (launcherCellAccessibilityText ({}, 0, {}, false, false, false)
           == "Unnamed track, scene 1, empty audio cell; drop an audio clip here");
}

TEST_CASE ("Wave editor accessibility text reports cursor, trim, selection, and warp state",
           "[ui][accessibility]")
{
    CHECK (waveEditorAccessibilityText (false, 0.0, 0.0, 1.0, false, 0.0, 0.0, 0)
           == "No sample loaded");
    CHECK (waveEditorAccessibilityText (true, 0.25, 0.1, 0.9, false, 0.0, 0.0, 0)
           == "Cursor 25 percent, start 10 percent, end 90 percent, no selection");
    CHECK (waveEditorAccessibilityText (true, 0.625, 0.0, 1.0, true, 0.2, 0.7, 1)
           == "Cursor 63 percent, start 0 percent, end 100 percent, selection 20 percent to 70 percent, 1 warp marker");
    CHECK (waveEditorAccessibilityText (true, 1.0, 0.0, 1.0, false, 0.0, 0.0, 3)
           == "Cursor 100 percent, start 0 percent, end 100 percent, no selection, 3 warp markers");
}

TEST_CASE ("Wave editor keyboard contract covers cursor, selection, trim, and warp actions",
           "[ui][accessibility][keyboard]")
{
    WaveEditor editor;
    auto sample = std::make_shared<juce::AudioBuffer<float>> (1, 100);
    sample->clear();
    editor.setSample (sample);

    double placedCursor = -1.0;
    editor.onCursorPlaced = [&placedCursor] (double value) { placedCursor = value; };
    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (placedCursor == Catch::Approx (0.01));

    REQUIRE (editor.keyPressed (juce::KeyPress (
        juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (editor.hasSelection());
    CHECK (editor.getSelStart01() == Catch::Approx (0.01));
    CHECK (editor.getSelEnd01() == Catch::Approx (0.02));

    double start = -1.0, end = -1.0;
    editor.onStartChanged = [&start] (double value) { start = value; };
    editor.onEndChanged = [&end] (double value) { end = value; };
    REQUIRE (editor.keyPressed (juce::KeyPress ('[', {}, '[')));
    CHECK (start == Catch::Approx (0.02));
    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
    REQUIRE (editor.keyPressed (juce::KeyPress (']', {}, ']')));
    CHECK (end == Catch::Approx (1.0));

    double addedMarker = -1.0;
    int removedMarker = -1;
    editor.onWarpMarkerAdded = [&addedMarker] (double value) { addedMarker = value; };
    editor.onWarpMarkerRemoved = [&removedMarker] (int index) { removedMarker = index; };
    editor.setWarpMarkers ({ 0.25, 0.8 });
    REQUIRE (editor.keyPressed (juce::KeyPress ('w', {}, 'w')));
    CHECK (addedMarker == Catch::Approx (1.0));
    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
    CHECK (removedMarker == 1);

    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (editor.hasSelection());
}

TEST_CASE ("Wave editor envelope geometry maps ADS values to distinct draggable nodes",
           "[ui][waveform][envelope]")
{
    const juce::Rectangle<float> bounds (0.0f, 0.0f, 200.0f, 100.0f);
    const auto geometry = WaveEditor::envelopeGeometry (
        bounds, 20.0f, 180.0f, 0.5f, 2.0f, 0.25f, 1.0f, 4.0f);
    CHECK (geometry.attack.x == Catch::Approx (65.0f));
    CHECK (geometry.attack.y == Catch::Approx (3.0f));
    CHECK (geometry.decay.x == Catch::Approx (110.0f));
    CHECK (geometry.decay.y == Catch::Approx (73.5f));
    CHECK (geometry.sustain.x == Catch::Approx (148.5f));
    CHECK (geometry.sustain.y == Catch::Approx (73.5f));

    const auto clamped = WaveEditor::envelopeGeometry (
        bounds, 20.0f, 180.0f, 9.0f, 9.0f, -2.0f, 1.0f, 4.0f);
    CHECK (clamped.attack.x == Catch::Approx (110.0f));
    CHECK (clamped.decay.x == Catch::Approx (180.0f));
    CHECK (clamped.decay.y == Catch::Approx (97.0f));
    // When decay reaches the trim edge, sustain remains separately grabbable.
    CHECK (clamped.sustain.x == Catch::Approx (166.0f));
}

TEST_CASE ("Wave editor draws the envelope on the waveform's own time", "[ui][waveform]")
{
    // The envelope's level over time: up to full across the attack, down to
    // the sustain level across the decay, then held.
    CHECK (WaveEditor::envelopeLevelAt (-0.1f, 0.2f, 0.4f, 0.5f) == 0.0f);
    CHECK (WaveEditor::envelopeLevelAt (0.1f, 0.2f, 0.4f, 0.5f) == Approx (0.5f));
    CHECK (WaveEditor::envelopeLevelAt (0.2f, 0.2f, 0.4f, 0.5f) == Approx (1.0f));
    CHECK (WaveEditor::envelopeLevelAt (0.4f, 0.2f, 0.4f, 0.5f) == Approx (0.75f));
    CHECK (WaveEditor::envelopeLevelAt (0.6f, 0.2f, 0.4f, 0.5f) == Approx (0.5f));
    CHECK (WaveEditor::envelopeLevelAt (5.0f, 0.2f, 0.4f, 0.5f) == Approx (0.5f));
    CHECK (WaveEditor::envelopeLevelAt (0.0f, 0.0f, 0.4f, 0.5f) == Approx (1.0f));   // no attack: full at once

    // One second of envelope is as wide as one second of waveform. With 100
    // pixels to the second, a 0.5 s attack peaks 50 px after the start and a
    // 1 s decay ends 100 px after that, whatever the envelope's own maximum.
    const juce::Rectangle<float> plot (0.0f, 0.0f, 400.0f, 100.0f);
    const auto points = WaveEditor::timedEnvelopeGeometry (plot, 20.0f, 380.0f, 0.5f, 1.0f, 0.5f, 100.0f);
    CHECK (points.attack.x == Approx (70.0f));
    CHECK (points.decay.x == Approx (170.0f));
    CHECK (points.attack.y < points.decay.y);            // full level is higher up than the sustain level

    // A decay longer than the sample does not reach its end inside the
    // waveform: the point waits at the far marker, not part-way along. (The
    // old drawing put a 4 s decay 45% across a 0.9 s sample, as if the tail
    // were cut.)
    const auto longDecay = WaveEditor::timedEnvelopeGeometry (plot, 20.0f, 380.0f, 0.001f, 4.0f, 0.0f, 400.0f);
    CHECK (longDecay.decay.x == Approx (380.0f));
    const float levelAtEnd = WaveEditor::envelopeLevelAt (0.9f, 0.001f, 4.0f, 0.0f);
    CHECK (levelAtEnd > 0.75f);                           // the kick has barely faded when the sample runs out

    // A reversed sample runs from the right-hand marker leftwards.
    const auto reversed = WaveEditor::timedEnvelopeGeometry (plot, 380.0f, 20.0f, 0.5f, 1.0f, 0.5f, 100.0f);
    CHECK (reversed.attack.x == Approx (330.0f));
    CHECK (reversed.decay.x == Approx (230.0f));
}

TEST_CASE ("Wave editor handles and envelope points have a full-size grab zone", "[ui][waveform][touch]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto press = [] (WaveEditor& editor, float x, float y, bool released)
    {
        const juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), { x, y },
                                      juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &editor, &editor, juce::Time::getCurrentTime(), { x, y },
                                      juce::Time::getCurrentTime(), 1, false);
        if (released) editor.mouseUp (event); else editor.mouseDown (event);
    };
    const auto drag = [] (WaveEditor& editor, float x, float y)
    {
        const juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), { x, y },
                                      juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &editor, &editor, juce::Time::getCurrentTime(), { 0.0f, 0.0f },
                                      juce::Time::getCurrentTime(), 1, true);
        editor.mouseDrag (event);
    };
    auto sample = std::make_shared<juce::AudioBuffer<float>> (1, 1000);
    sample->clear();

    SECTION ("a trim handle is grabbed from 15 px away where the host edits the trim")
    {
        WaveEditor editor;
        editor.setBounds (0, 0, 402, 100);
        editor.setSample (sample);
        editor.setMarkers (0.25, 0.75, 0.0f, 0.0f, 1.0f);
        double start = -1.0;
        editor.onStartChanged = [&start] (double value) { start = value; };
        // The start handle is at x = 1 + 0.25 * 400 = 101.
        press (editor, 116.0f, 60.0f, false);
        drag (editor, 141.0f, 60.0f);
        press (editor, 141.0f, 60.0f, true);
        CHECK (start == Catch::Approx (0.35));
        CHECK_FALSE (editor.hasSelection());
    }

    SECTION ("the same press starts a selection where nothing edits the trim")
    {
        WaveEditor editor;
        editor.setBounds (0, 0, 402, 100);
        editor.setSample (sample);
        editor.setMarkers (0.25, 0.75, 0.0f, 0.0f, 1.0f);
        press (editor, 116.0f, 60.0f, false);
        drag (editor, 201.0f, 60.0f);
        CHECK (editor.hasSelection());
        CHECK (editor.getSelStart01() == Catch::Approx (0.2875));
    }

    SECTION ("the buttons' zoom centres on the place last pressed")
    {
        WaveEditor editor;
        editor.setBounds (0, 0, 402, 100);
        editor.setSample (sample);
        press (editor, 321.0f, 60.0f, false);    // 0.8 of the way along
        press (editor, 321.0f, 60.0f, true);
        editor.zoomBy (0.5);
        CHECK (editor.isZoomedIn());
        CHECK (editor.getViewStart01() == Catch::Approx (0.5));    // 0.8 +/- 0.25, held inside the sample
        CHECK (editor.getViewEnd01() == Catch::Approx (1.0));
        editor.zoomBy (2.0);
        CHECK_FALSE (editor.isZoomedIn());
    }
}

#if JUCE_LINUX
TEST_CASE ("Linux realtime helper: thread bookkeeping and the run-time budget", "[engine][realtime]")
{
    namespace rt = dishsoap::realtime;
    const int self = rt::currentThreadId();
    CHECK (self > 0);
    CHECK (rt::threadExists (self));
    CHECK_FALSE (rt::threadExists (0));
    CHECK_FALSE (rt::threadExists (0x3ffffff0));

    // Nonsense is refused without touching the bus.
    CHECK_FALSE (rt::makeThreadRealtime (0, 1));
    CHECK_FALSE (rt::makeThreadRealtime (self, -1));
    CHECK_FALSE (rt::makeThreadRealtime (self, rt::detail::maxThreads));

    // The device thread announces itself once; the message thread takes it once.
    int announced = 0;
    std::thread device ([&announced]
    {
        rt::noteDeviceThread();
        rt::noteDeviceThread();
        announced = rt::currentThreadId();
    });
    device.join();
    CHECK (rt::takeDeviceThreadToPromote() == announced);
    CHECK (rt::takeDeviceThreadToPromote() == 0);

    // When the kernel says a promoted thread used up its realtime run time,
    // every remembered thread is forgotten (and put back to ordinary
    // scheduling) and the caller can see that it happened.
    rt::clearBudgetExceeded();
    rt::detail::promoted[3].store (self);
    rt::detail::onBudgetExceeded (0);
    CHECK (rt::budgetWasExceeded());
    CHECK (rt::detail::promoted[3].load() == 0);
    CHECK_FALSE (rt::threadIsRealtime (self));
    rt::clearBudgetExceeded();
    CHECK_FALSE (rt::budgetWasExceeded());
}

TEST_CASE ("Linux realtime helper: a promoted thread that overruns its budget is demoted, not killed", "[engine][realtime]")
{
    // The kernel stops a process whose realtime thread runs past the cap
    // RealtimeKit requires. This is the safety net: the warning signal must
    // put the thread back to ordinary scheduling before that happens. It
    // needs a desktop with RealtimeKit; elsewhere there is nothing to test.
    namespace rt = dishsoap::realtime;
    rt::clearBudgetExceeded();
    std::atomic<int> threadId { 0 };
    std::atomic<bool> spin { false }, stop { false }, stillRealtimeAfterWarning { false };
    std::thread runaway ([&]
    {
        threadId.store (rt::currentThreadId());
        while (! spin.load() && ! stop.load())
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        // No pause from here on: exactly what the cap is there to stop.
        const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds (2);
        while (! stop.load() && ! rt::budgetWasExceeded() && std::chrono::steady_clock::now() < giveUp) {}
        // Keep going, still without a pause, for well over the time between
        // the warning and the kernel's stop. A thread the warning failed to
        // put back to ordinary scheduling does not survive this.
        if (rt::budgetWasExceeded())
        {
            stillRealtimeAfterWarning.store (rt::threadIsRealtime (rt::currentThreadId()));
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds (600);
            while (! stop.load() && std::chrono::steady_clock::now() < until) {}
        }
    });
    while (threadId.load() == 0)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));

    if (! rt::makeThreadRealtime (threadId.load(), 5))
    {
        stop.store (true);
        runaway.join();
        WARN ("RealtimeKit did not grant a realtime thread here; the budget safety net was not exercised");
        return;
    }
    spin.store (true);
    runaway.join();   // still running at all means the process was not stopped

    if (rt::budgetWasExceeded())
    {
        CHECK_FALSE (stillRealtimeAfterWarning.load());
        CHECK (rt::detail::promoted[5].load() == 0);
    }
    else
        WARN ("The thread lost its realtime scheduling before using up its budget (a scheduler service reset it)");
    rt::clearBudgetExceeded();
}

TEST_CASE ("Linux threads: JUCE threads start in a program that runs under SCHED_IDLE", "[engine][threads]")
{
    // A desktop scheduler service can put a program under SCHED_IDLE, which
    // it cannot leave without privileges. JUCE asks for an explicit policy
    // for every thread, so each one was refused and no timer ever ran (see
    // cmake/JuceThreadFixes.cmake). Only one thread of this test goes there:
    // it cannot come back, so it must not be the test runner's own.
    struct PolicyProbe : juce::Thread
    {
        PolicyProbe() : juce::Thread ("policy probe") {}
        void run() override { policy.store (::sched_getscheduler (0) & ~SCHED_RESET_ON_FORK); }
        std::atomic<int> policy { -1 };
    };

    // What the system itself does with a thread that asks for `policy`
    // outright, as JUCE does: the test also holds where leaving SCHED_IDLE or
    // realtime scheduling is allowed.
    const auto systemAllows = [] (int policy, int priority)
    {
        pthread_attr_t attributes;
        pthread_attr_init (&attributes);
        struct sched_param wanted {};
        wanted.sched_priority = priority;
        pthread_attr_setinheritsched (&attributes, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy (&attributes, policy);
        pthread_attr_setschedparam (&attributes, &wanted);
        pthread_t thread {};
        const bool created = pthread_create (&thread, &attributes,
                                             [] (void*) -> void* { return nullptr; }, nullptr) == 0;
        if (created)
            pthread_join (thread, nullptr);
        pthread_attr_destroy (&attributes);
        return created;
    };

    struct Outcome
    {
        bool idle = false, stayedIdle = false, ordinaryAllowed = false, realtimeAllowed = false;
        bool ordinaryStarted = false, ordinaryFinished = false;
        bool realtimeStarted = false, realtimeFinished = false, startedAfterRefusal = false;
        int ordinaryPolicy = -1, realtimePolicy = -1, policyAfterRefusal = -1;
    };

    const auto runUnderIdle = [&] (Outcome& outcome)
    {
        struct sched_param none {};
        outcome.idle = ::sched_setscheduler (0, SCHED_IDLE, &none) == 0;
        if (! outcome.idle)
            return;
        outcome.ordinaryAllowed = systemAllows (SCHED_OTHER, 0);
        outcome.realtimeAllowed = systemAllows (SCHED_RR, 1);

        {
            PolicyProbe ordinary;
            outcome.ordinaryStarted  = ordinary.startThread();
            outcome.ordinaryFinished = ordinary.waitForThreadToExit (10000);
            outcome.ordinaryPolicy   = ordinary.policy.load();
        }

        // The render workers' sequence: ask for realtime, and fall back to an
        // ordinary thread on the same object if that is refused.
        PolicyProbe realtime;
        outcome.realtimeStarted  = realtime.startRealtimeThread (juce::Thread::RealtimeOptions().withPriority (0));
        outcome.realtimeFinished = realtime.waitForThreadToExit (10000);
        outcome.realtimePolicy   = realtime.policy.load();
        if (! outcome.realtimeStarted)
        {
            outcome.startedAfterRefusal = realtime.startThread (juce::Thread::Priority::high)
                                       && realtime.waitForThreadToExit (10000);
            outcome.policyAfterRefusal  = realtime.policy.load();
        }
        outcome.stayedIdle = ::sched_getscheduler (0) == SCHED_IDLE;
    };

    // The same scheduler service may put the parent thread back to ordinary
    // scheduling part way through, which makes the results mean nothing.
    Outcome outcome;
    for (int attempt = 0; attempt < 5 && ! outcome.stayedIdle; ++attempt)
    {
        outcome = {};
        std::thread idleParent ([&] { runUnderIdle (outcome); });
        idleParent.join();
        REQUIRE (outcome.idle);
    }
    REQUIRE (outcome.stayedIdle);
    if (outcome.ordinaryAllowed)
        WARN ("This account may leave SCHED_IDLE, so the refused request was not exercised");
    const int expected = outcome.ordinaryAllowed ? SCHED_OTHER : SCHED_IDLE;

    CHECK (outcome.ordinaryStarted);
    CHECK (outcome.ordinaryFinished);
    CHECK (outcome.ordinaryPolicy == expected);

    // A realtime request is granted or refused, never quietly downgraded: its
    // callers depend on the refusal.
    CHECK (outcome.realtimeStarted == outcome.realtimeAllowed);
    CHECK (outcome.realtimeFinished);
    if (outcome.realtimeStarted)
        CHECK (outcome.realtimePolicy == SCHED_RR);
    else
    {
        CHECK (outcome.realtimePolicy == -1);   // the refused thread never ran
        CHECK (outcome.startedAfterRefusal);
        CHECK (outcome.policyAfterRefusal == expected);
    }
}
#endif

TEST_CASE ("Hardware-bounce input capture is independent of armed-track recording",
           "[engine][export][hardware]")
{
    PlaybackEngine engine;
    engine.prepare (48000.0, 64);
    REQUIRE_FALSE (engine.isRecording());

    juce::AudioBuffer<float> input (PlaybackEngine::maxRecordInputChannels, 64);
    input.clear();
    for (int i = 0; i < input.getNumSamples(); ++i)
    {
        input.setSample (0, i, 0.25f);
        input.setSample (1, i, -0.5f);
    }

    engine.startRealtimeBounceCapture();
    CHECK (engine.isRealtimeBounceCapturing());
    CHECK_FALSE (engine.isRecording());
    engine.captureInput (input);

    juce::AudioBuffer<float> captured (PlaybackEngine::maxRecordInputChannels, 64);
    REQUIRE (engine.popRecorded (captured) == 64);
    CHECK (captured.getSample (0, 32) == Approx (0.25f));
    CHECK (captured.getSample (1, 32) == Approx (-0.5f));

    engine.stopRealtimeBounceCapture();
    CHECK_FALSE (engine.isRealtimeBounceCapturing());
    engine.captureInput (input);
    CHECK (engine.popRecorded (captured) == 0);
}

TEST_CASE ("Recording preserves independent device inputs and extracts track routes",
           "[engine][record]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (48000.0, samples);

    juce::AudioBuffer<float> deviceInput (4, samples);
    for (int ch = 0; ch < deviceInput.getNumChannels(); ++ch)
        for (int i = 0; i < samples; ++i)
            deviceInput.setSample (ch, i, 0.1f * (float) (ch + 1));

    engine.startRecording();
    CHECK_FALSE (engine.isRecordCaptureActive());
    engine.captureInput (deviceInput);
    CHECK (engine.isRecordCaptureActive());
    engine.stopRecording();
    CHECK_FALSE (engine.isRecordCaptureActive());

    juce::AudioBuffer<float> drained (PlaybackEngine::maxRecordInputChannels, samples);
    drained.clear();
    REQUIRE (engine.popRecorded (drained) == samples);
    for (int ch = 0; ch < 4; ++ch)
        CHECK (drained.getSample (ch, 17) == Approx (0.1f * (float) (ch + 1)));
    CHECK (drained.getSample (4, 17) == Approx (0.0f));

    juce::AudioBuffer<float> mono (1, samples), stereo (2, samples);
    TakeRecorder::copyInputRoute (drained, mono, 2, 1, samples);
    TakeRecorder::copyInputRoute (drained, stereo, 0, 2, samples);
    CHECK (mono.getSample (0, 17) == Approx (0.3f));
    CHECK (stereo.getSample (0, 17) == Approx (0.1f));
    CHECK (stereo.getSample (1, 17) == Approx (0.2f));
}

TEST_CASE ("A new recording cannot inherit undrained input from an aborted take",
           "[engine][record]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.prepare (48000.0, samples);

    juce::AudioBuffer<float> input (2, samples);
    input.clear();
    for (int i = 0; i < samples; ++i)
        input.setSample (0, i, 0.25f);

    engine.startRecording();
    engine.captureInput (input);
    engine.stopRecording();
    // Deliberately do not pop the first take: this models a document reset or
    // another aborted capture path that has no file writer to consume it.

    input.clear();
    for (int i = 0; i < samples; ++i)
        input.setSample (0, i, 0.75f);
    engine.startRecording();
    engine.captureInput (input);
    engine.stopRecording();

    juce::AudioBuffer<float> captured (PlaybackEngine::maxRecordInputChannels,
                                       samples * 2);
    captured.clear();
    REQUIRE (engine.popRecorded (captured) == samples);
    CHECK (captured.getSample (0, 17) == Approx (0.75f));
    CHECK (engine.popRecorded (captured) == 0);
}

TEST_CASE ("A process block from the previous take cannot enter new resample capture",
           "[engine][record][resample]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.prepare (48000.0, samples);
    auto state = std::make_unique<EngineState>();
    state->resampleSourceIndices = { -1 };
    engine.setState (std::move (state));

    juce::AudioBuffer<float> input (2, samples);
    input.clear();
    juce::AudioBuffer<float> output (2, samples);
    juce::AudioBuffer<float> captured (PlaybackEngine::maxResampleTargets * 2,
                                       samples);

    // captureInput belongs to the old audio callback; simulate Stop/Record
    // arriving before that callback reaches process().
    engine.startRecording();
    engine.captureInput (input);
    engine.stopRecording();
    engine.startRecording();
    engine.process (output);
    CHECK (engine.popResampled (captured) == 0);

    engine.captureInput (input);
    engine.process (output);
    engine.stopRecording();
    CHECK (engine.popResampled (captured) == samples);
}

TEST_CASE ("MIDI record gate matches count-in and auto-punch audio capture",
           "[engine][record][midi]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.prepare (1000.0, samples);
    engine.setState (std::make_unique<EngineState>());
    juce::AudioBuffer<float> input (2, samples);
    input.clear();

    SECTION ("count-in does not admit MIDI into the take")
    {
        engine.setCountInBars (1);
        engine.requestCountIn();
        engine.startRecording();
        engine.captureInput (input);
        CHECK_FALSE (engine.isRecordCaptureActive());
    }

    SECTION ("auto-punch admits MIDI only inside its first capture window")
    {
        engine.setPunch (true, 0.2, 0.4);
        engine.seekSeconds (0.1);
        engine.process (input);
        engine.startRecording();
        engine.captureInput (input);
        CHECK_FALSE (engine.isRecordCaptureActive());

        engine.seekSeconds (0.25);
        engine.process (input);
        engine.captureInput (input);
        CHECK (engine.isRecordCaptureActive());

        engine.seekSeconds (0.5);
        engine.process (input);
        engine.captureInput (input);
        CHECK_FALSE (engine.isRecordCaptureActive());
    }
}

TEST_CASE ("Cycle recording publishes sample-accurate pass boundaries",
           "[engine][record][loop]")
{
    constexpr int block = 100;
    PlaybackEngine engine;
    engine.prepare (1000.0, block);
    engine.setState (std::make_unique<EngineState>());
    engine.setLoop (true, 0.2, 0.5);
    engine.seekSeconds (0.2);

    juce::AudioBuffer<float> io (2, block);
    engine.process (io);   // consume the seek while stopped
    engine.startRecording();
    engine.play();
    for (int callback = 0; callback < 8; ++callback)
    {
        io.clear();
        engine.captureInput (io);
        engine.process (io);
    }
    engine.stopRecording();

    const auto boundaries = engine.getRecordLoopBoundaries();
    REQUIRE (boundaries.size() == 2);
    CHECK (boundaries[0] == 300);
    CHECK (boundaries[1] == 600);
    CHECK (engine.getRecordStartSeconds() == Approx (0.2));
}

TEST_CASE ("Recorded loop passes share one source with exact offsets",
           "[engine][record][loop]")
{
    const auto passes = TakeRecorder::planLoopPasses (
        750, { 300, 300, -4, 600, 900 }, 1.2, 1.0);
    REQUIRE (passes.size() == 3);
    CHECK (passes[0].sourceOffsetSamples == 0);
    CHECK (passes[0].numSamples == 300);
    CHECK (passes[0].timelineStartSeconds == Approx (1.2));
    CHECK (passes[1].sourceOffsetSamples == 300);
    CHECK (passes[1].numSamples == 300);
    CHECK (passes[1].timelineStartSeconds == Approx (1.0));
    CHECK (passes[2].sourceOffsetSamples == 600);
    CHECK (passes[2].numSamples == 150);
    CHECK (passes[2].timelineStartSeconds == Approx (1.0));

    const auto single = TakeRecorder::planLoopPasses (64, {}, 2.0, 1.0);
    REQUIRE (single.size() == 1);
    CHECK (single[0].numSamples == 64);
    CHECK (single[0].timelineStartSeconds == Approx (2.0));
}

TEST_CASE ("Input monitoring follows armed track routes", "[engine][record][monitor]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (48000.0, samples);
    engine.setMonitorInputRoutes ({ { 2, 1, 0 }, { 2, 1, 1 } });
    engine.setMonitoring (true);

    juce::AudioBuffer<float> deviceInput (4, samples);
    deviceInput.clear();
    for (int i = 0; i < samples; ++i)
        deviceInput.setSample (2, i, 0.5f);
    engine.captureInput (deviceInput);

    juce::AudioBuffer<float> output (2, samples);
    engine.process (output);
    CHECK (output.getSample (0, 17) == Approx (0.35355339f).margin (1.0e-5f));
    CHECK (output.getSample (1, 17) == Approx (0.35355339f).margin (1.0e-5f));
}

TEST_CASE ("Low-latency monitoring bypasses the processed track path",
           "[engine][record][monitor]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (48000.0, samples);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.trimDb = -6.0f;
    state->tracks.push_back (track);
    state->renderOrder = { 0 };
    engine.setState (std::move (state));
    engine.setMonitorInputRoutes ({ { 0, 1, 0 } });
    engine.setMonitoring (true);

    juce::AudioBuffer<float> input (1, samples);
    input.clear();
    for (int i = 0; i < samples; ++i)
        input.setSample (0, i, 0.5f);

    engine.setLowLatencyMonitoring (false);
    engine.startRecording();
    engine.captureInput (input);
    juce::AudioBuffer<float> processed (2, samples);
    engine.process (processed);
    engine.stopRecording();
    const float expectedProcessed = 0.5f
        * juce::Decibels::decibelsToGain (-6.0f) * 0.70710678f;
    CHECK (processed.getSample (0, 17)
           == Approx (expectedProcessed).margin (1.0e-5f));
    juce::AudioBuffer<float> recorded (PlaybackEngine::maxRecordInputChannels,
                                       samples);
    recorded.clear();
    REQUIRE (engine.popRecorded (recorded) == samples);
    CHECK (recorded.getSample (0, 17) == Approx (0.5f));

    engine.setLowLatencyMonitoring (true);
    engine.captureInput (input);
    juce::AudioBuffer<float> direct (2, samples);
    engine.process (direct);
    CHECK (direct.getSample (0, 17) == Approx (0.5f * 0.70710678f).margin (1.0e-5f));
    CHECK (direct.getSample (0, 17) > processed.getSample (0, 17));
}

TEST_CASE ("Bus and master resampling share a sample-locked bounded capture",
           "[engine][record][resample]")
{
    constexpr int samples = 64;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (48000.0, samples);

    auto state = std::make_unique<EngineState>();
    TrackVoice source;
    source.captureLatencySamples = 11;
    state->tracks.push_back (source);
    state->renderOrder = { 0 };
    state->masterOutputLatencySamples = 23;
    state->resampleSourceIndices = { 0, -1, -2 };
    engine.setState (std::move (state));

    engine.setMonitorInputRoutes ({ { 0, 2, 0 } });
    engine.setLowLatencyMonitoring (false);
    engine.setMonitoring (true);
    engine.startRecording();
    engine.play();

    juce::AudioBuffer<float> input (2, samples);
    for (int i = 0; i < samples; ++i)
    {
        input.setSample (0, i, 0.2f);
        input.setSample (1, i, 0.4f);
    }
    engine.captureInput (input);
    juce::AudioBuffer<float> output (2, samples);
    engine.process (output);
    engine.stopRecording();

    juce::AudioBuffer<float> captured (PlaybackEngine::maxResampleTargets * 2,
                                       samples);
    captured.clear();
    REQUIRE (engine.popResampled (captured) == samples);
    CHECK (captured.getSample (0, 17) == Approx (captured.getSample (2, 17)));
    CHECK (captured.getSample (1, 17) == Approx (captured.getSample (3, 17)));
    CHECK (captured.getMagnitude (0, 0, samples) > 0.0f);
    CHECK (captured.getMagnitude (4, 0, samples) == Approx (0.0f));
    CHECK (captured.getMagnitude (5, 0, samples) == Approx (0.0f));
    CHECK (engine.getResampleLatencySamples (0) == 11);
    CHECK (engine.getResampleLatencySamples (1) == 23);
    CHECK (engine.getResampleLatencySamples (2) == 0);
}

// ─────────────────────────────────────────────────────────────────────────────
//  These tests run the REAL audio callback (PlaybackEngine::process) against a
//  known input and inspect the output samples. No device, no ears.
//
//  Test config: 48 kHz, 512-sample blocks. We always prepare() with the same
//  block size we process, since the engine's internal buffers are sized to the
//  prepared maximum.
//
//  Levels to remember:
//   • a centre-panned track at unity uses the constant-power law, so each
//     channel is scaled by cos(π/4) = sin(π/4) ≈ 0.70711.
//   • track gain (0 dB) and pan (centre) smoothers start already settled in
//     prepare(), so a centre/unity track needs no warm-up; pan MOVES do ramp
//     over ~30 ms, so those tests render past the ramp and check the tail.
// ─────────────────────────────────────────────────────────────────────────────

namespace
{
    constexpr double kRate  = 48000.0;
    constexpr int    kBlock = 512;
    constexpr float  kCentre = 0.70710678f;   // cos(π/4)

    // Minimal deterministic processor for exercising the host's auxiliary-bus
    // path. Any signal on input bus 1 mutes the stereo main bus; no plugin
    // format, scanner or device is involved.
    class KeyMuteProcessor final : public juce::AudioProcessor
    {
    public:
        KeyMuteProcessor()
            : AudioProcessor (BusesProperties()
                .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output",    juce::AudioChannelSet::stereo(), true))
        {}

        const juce::String getName() const override { return "Key mute test"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer,
                           juce::MidiBuffer&) override
        {
            auto main = getBusBuffer (buffer, false, 0);
            auto key  = getBusBuffer (buffer, true, 1);
            float keyPeak = 0.0f;
            for (int ch = 0; ch < key.getNumChannels(); ++ch)
                keyPeak = juce::jmax (keyPeak,
                    key.getMagnitude (ch, 0, key.getNumSamples()));
            if (keyPeak > 0.01f)
                main.clear();
        }

        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    class MultiOutProcessor final : public juce::AudioProcessor
    {
    public:
        MultiOutProcessor()
            : AudioProcessor (BusesProperties()
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Out 2", juce::AudioChannelSet::stereo(), true))
        {}

        const juce::String getName() const override { return "Multi-out test"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer,
                           juce::MidiBuffer&) override
        {
            buffer.clear();
            auto main = getBusBuffer (buffer, false, 0);
            auto aux  = getBusBuffer (buffer, false, 1);
            for (int ch = 0; ch < main.getNumChannels(); ++ch)
                juce::FloatVectorOperations::clear (main.getWritePointer (ch),
                                                    main.getNumSamples());
            for (int ch = 0; ch < aux.getNumChannels(); ++ch)
                juce::FloatVectorOperations::fill (aux.getWritePointer (ch), 0.8f,
                                                   aux.getNumSamples());
        }

        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    class MidiCaptureProcessor final : public juce::AudioProcessor
    {
    public:
        explicit MidiCaptureProcessor (bool accepts)
            : AudioProcessor (BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              midiInput (accepts)
        {}

        const juce::String getName() const override { return "MIDI capture test"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            capturedNotes.clear();
            for (const auto metadata : midi)
            {
                const auto message = metadata.getMessage();
                if (message.isNoteOnOrOff())
                    capturedNotes.push_back (message);
                if (message.isNoteOn())
                {
                    sawNoteOn = true;
                    ++noteOnCount;
                    lastNoteChannel = message.getChannel();
                    noteOnOffset = metadata.samplePosition;
                    lastNote = message.getNoteNumber();
                    lastVelocity = message.getFloatVelocity();
                }
                if (message.isNoteOff())
                {
                    sawNoteOff = true;
                    noteOffOffset = metadata.samplePosition;
                }
                if (message.isPitchWheel())
                {
                    sawPitchWheel = true;
                    lastExpressionChannel = message.getChannel();
                }
                if (message.isController()
                    && (message.getControllerNumber() == 100
                        || message.getControllerNumber() == 101))
                    sawMpeRpn = true;
                if (message.isController() && message.getControllerNumber() == 74)
                {
                    sawController = true;
                    lastControllerValue = message.getControllerValue();
                }
                if (message.isAftertouch())
                {
                    sawPolyPressure = true;
                    lastPressureNote = message.getNoteNumber();
                }
            }
            if (outputLevel != 0.0f)
                for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                    juce::FloatVectorOperations::fill (
                        buffer.getWritePointer (channel), outputLevel,
                        buffer.getNumSamples());
            if (clearsMidi)
                midi.clear();
        }
        bool acceptsMidi() const override { return midiInput; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        bool sawNoteOn = false;
        int noteOnCount = 0;
        std::vector<juce::MidiMessage> capturedNotes;
        bool sawNoteOff = false;
        int noteOnOffset = -1;
        int noteOffOffset = -1;
        int lastNote = -1;
        float lastVelocity = 0.0f;
        bool sawPitchWheel = false;
        bool sawMpeRpn = false;
        bool sawController = false;
        int lastControllerValue = -1;
        bool sawPolyPressure = false;
        int lastPressureNote = -1;
        int lastNoteChannel = 0;
        int lastExpressionChannel = 0;
        float outputLevel = 0.0f;
        // JUCE empties the buffer after every hosted VST3 (it then holds only
        // the plug-in's own MIDI output), and most bundled instruments clear it.
        bool clearsMidi = false;

    private:
        bool midiInput = false;
    };

    class GraphLoadProcessor final : public juce::AudioProcessor
    {
    public:
        GraphLoadProcessor()
            : AudioProcessor (BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

        const juce::String getName() const override { return "Graph load"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                {
                    float value = buffer.getSample (ch, i);
                    for (int pass = 0; pass < 64; ++pass)
                        value = std::sin (value + (float) pass * 0.0001f);
                    buffer.setSample (ch, i, value);
                }
        }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    class TestRenderProxy final : public PluginRenderProxy
    {
    public:
        explicit TestRenderProxy (int latency, float initial = 1.0f)
            : latencySamples (latency), value (initial) {}

        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&,
                           const juce::AudioPlayHead::PositionInfo& position) noexcept override
        {
            ++processCalls;
            if (const auto tempo = position.getBpm()) lastBpm = *tempo;
            if (const auto ppq = position.getPpqPosition()) lastPpq = *ppq;
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                juce::FloatVectorOperations::multiply (audio.getWritePointer (channel), value,
                                                       audio.getNumSamples());
            return ! failProcessing;
        }

        bool prepareOfflinePass (std::uint64_t serial) noexcept override
        {
            if (serial != lastOfflineSerial)
            {
                lastOfflineSerial = serial;
                ++offlinePreparations;
            }
            return ! failPreparation;
        }

        bool setParameterValue (int index, float normalised) noexcept override
        {
            if (index != 0) return false;
            value = juce::jlimit (0.0f, 1.0f, normalised);
            ++parameterWrites;
            return true;
        }

        int getParameterCount() const noexcept override { return 1; }
        int getLatencySamples() const noexcept override { return latencySamples; }
        bool acceptsMidi() const noexcept override { return false; }

        int latencySamples = 0;
        float value = 1.0f;
        int processCalls = 0;
        int parameterWrites = 0;
        int offlinePreparations = 0;
        std::uint64_t lastOfflineSerial = 0;
        bool failPreparation = false;
        bool failProcessing = false;
        double lastBpm = 0.0;
        double lastPpq = -1.0;
    };

    class SidechainRenderProxy final : public PluginRenderProxy
    {
    public:
        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&,
                           const juce::AudioPlayHead::PositionInfo&) noexcept override
        {
            channelsSeen = audio.getNumChannels();
            if (channelsSeen >= 4)
            {
                keyLeft = audio.getSample (2, 0);
                keyRight = audio.getSample (3, 0);
                if (std::abs (keyLeft) + std::abs (keyRight) > 0.001f)
                    for (int channel = 0; channel < 2; ++channel)
                        audio.clear (channel, 0, audio.getNumSamples());
            }
            return true;
        }

        bool setParameterValue (int, float) noexcept override { return false; }
        int getParameterCount() const noexcept override { return 0; }
        int getLatencySamples() const noexcept override { return 0; }
        bool acceptsMidi() const noexcept override { return false; }

        int channelsSeen = 0;
        float keyLeft = 0.0f;
        float keyRight = 0.0f;
    };

    class MultiOutRenderProxy final : public PluginRenderProxy
    {
    public:
        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi,
                           const juce::AudioPlayHead::PositionInfo&) noexcept override
        {
            channelsSeen = audio.getNumChannels();
            midiEventsSeen += midi.getNumEvents();
            audio.clear();
            for (int channel = 2; channel < audio.getNumChannels(); ++channel)
                juce::FloatVectorOperations::fill (audio.getWritePointer (channel), 0.8f,
                                                   audio.getNumSamples());
            return true;
        }

        bool setParameterValue (int, float) noexcept override { return false; }
        int getParameterCount() const noexcept override { return 0; }
        int getLatencySamples() const noexcept override { return 0; }
        bool acceptsMidi() const noexcept override { return true; }

        int channelsSeen = 0;
        int midiEventsSeen = 0;
    };

    class AuxEffectRenderProxy final : public PluginRenderProxy
    {
    public:
        explicit AuxEffectRenderProxy (float output) : auxOutput (output) {}

        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&,
                           const juce::AudioPlayHead::PositionInfo&) noexcept override
        {
            channelsSeen = audio.getNumChannels();
            inputSeen = audio.getNumChannels() > 0 && audio.getNumSamples() > 0
                ? audio.getSample (0, 0) : 0.0f;
            audio.clear();
            for (int channel = 2; channel < audio.getNumChannels(); ++channel)
                juce::FloatVectorOperations::fill (audio.getWritePointer (channel),
                                                   auxOutput, audio.getNumSamples());
            return true;
        }

        bool setParameterValue (int, float) noexcept override { return false; }
        int getParameterCount() const noexcept override { return 0; }
        int getLatencySamples() const noexcept override { return 0; }
        bool acceptsMidi() const noexcept override { return false; }

        float auxOutput = 0.0f;
        float inputSeen = 0.0f;
        int channelsSeen = 0;
    };

    class MidiTransposeRenderProxy final : public PluginRenderProxy
    {
    public:
        bool processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi,
                           const juce::AudioPlayHead::PositionInfo&) noexcept override
        {
            channelsSeen = audio.getNumChannels();
            juce::MidiBuffer transformed;
            for (const auto metadata : midi)
            {
                auto message = metadata.getMessage();
                if (message.isNoteOnOrOff())
                    message.setNoteNumber (juce::jlimit (0, 127,
                                                         message.getNoteNumber() + 12));
                transformed.addEvent (message, metadata.samplePosition);
            }
            midi.swapWith (transformed);
            ++processCalls;
            return true;
        }

        bool setParameterValue (int, float) noexcept override { return false; }
        int getParameterCount() const noexcept override { return 0; }
        int getLatencySamples() const noexcept override { return 0; }
        bool acceptsMidi() const noexcept override { return true; }

        int channelsSeen = 0;
        int processCalls = 0;
    };

    // A mono sample buffer holding a constant value (DC) — the simplest signal
    // to reason about through gain/pan/fades.
    std::shared_ptr<LoadedSample> makeDc (double seconds, float value)
    {
        auto s = std::make_shared<LoadedSample>();
        s->sampleRate    = kRate;
        s->lengthSeconds = seconds;
        s->buffer.setSize (1, (int) (kRate * seconds));
        for (int i = 0; i < s->buffer.getNumSamples(); ++i)
            s->buffer.setSample (0, i, value);
        return s;
    }

    // A STEREO DC buffer - the two channels hold different constants, so a pan
    // test can see which input channel ended up where.
    std::shared_ptr<LoadedSample> makeStereoDc (double seconds, float l, float r)
    {
        auto s = std::make_shared<LoadedSample>();
        s->sampleRate    = kRate;
        s->lengthSeconds = seconds;
        s->buffer.setSize (2, (int) (kRate * seconds));
        for (int i = 0; i < s->buffer.getNumSamples(); ++i)
        {
            s->buffer.setSample (0, i, l);
            s->buffer.setSample (1, i, r);
        }
        return s;
    }

    // One audio track, one clip starting at t=0, filling the snapshot.
    std::unique_ptr<EngineState> oneClip (std::shared_ptr<const LoadedSample> samp,
                                          float pan = 0.0f,
                                          double fadeIn = 0.0, double fadeOut = 0.0,
                                          int pdcDelay = 0, bool audible = true)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv;
        tv.isMidi = false;
        tv.audible = audible;
        tv.gainDb = 0.0f;
        tv.pan = pan;
        tv.outputIndex = -1;
        tv.pdcDelaySamples = pdcDelay;

        ClipVoice cv;
        cv.sample = samp;
        cv.startSeconds = 0.0;
        cv.lengthSeconds = samp->lengthSeconds;
        cv.offsetSeconds = 0.0;
        cv.fadeInSeconds = fadeIn;
        cv.fadeOutSeconds = fadeOut;
        cv.gain = 1.0f;
        tv.clips.push_back (std::move (cv));

        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };
        return st;
    }

    // Process `numBlocks` blocks and return channel `ch` concatenated. Sample k
    // of the result corresponds to song-time k / kRate.
    std::vector<float> renderConcat (PlaybackEngine& engine, int numBlocks, int ch)
    {
        juce::AudioBuffer<float> buf (2, kBlock);
        std::vector<float> out;
        out.reserve ((size_t) numBlocks * kBlock);
        for (int b = 0; b < numBlocks; ++b)
        {
            engine.process (buf);
            for (int i = 0; i < kBlock; ++i)
                out.push_back (buf.getSample (ch, i));
        }
        return out;
    }

    float maxAbs (const std::vector<float>& v)
    {
        float m = 0.0f;
        for (float x : v) m = std::max (m, std::abs (x));
        return m;
    }
}

TEST_CASE ("Offline track tap captures an exact processed bus without master leakage",
           "[engine][export][stems]")
{
    auto makeBusState = [] (bool addUnrelated)
    {
        auto state = std::make_unique<EngineState>();

        TrackVoice source;
        source.outputIndex = 1;
        ClipVoice sourceClip;
        sourceClip.sample = makeDc (2.0, 0.8f);
        sourceClip.lengthSeconds = 2.0;
        source.clips.push_back (std::move (sourceClip));
        state->tracks.push_back (std::move (source));

        TrackVoice bus;
        bus.outputIndex = -1;
        bus.gainDb = -3.0f;
        state->tracks.push_back (std::move (bus));
        state->renderOrder = { 0, 1 };

        if (addUnrelated)
        {
            TrackVoice other;
            other.outputIndex = -1;
            ClipVoice otherClip;
            otherClip.sample = makeDc (2.0, 0.4f);
            otherClip.lengthSeconds = 2.0;
            other.clips.push_back (std::move (otherClip));
            state->tracks.push_back (std::move (other));
            state->renderOrder.push_back (2);
        }
        return state;
    };

    auto renderTail = [&] (bool unrelated, int tap)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (makeBusState (unrelated));
        engine.setExportTrackTap (tap);
        engine.play();
        return renderConcat (engine, 8, 0).back();
    };

    const float busReference = renderTail (false, -1);
    const float fullMix = renderTail (true, -1);
    const float tappedBus = renderTail (true, 1);
    CHECK (fullMix > busReference + 0.05f);
    CHECK (tappedBus == Approx (busReference).margin (1.0e-4f));
}

TEST_CASE ("Pre-fader freeze tap excludes fader pan and PDC padding",
           "[engine][export][freeze]")
{
    auto state = oneClip (makeDc (2.0, 0.5f));
    state->tracks[0].gainDb = -18.0f;
    state->tracks[0].pan = 1.0f;
    state->tracks[0].pdcDelaySamples = 96;

    PlaybackEngine engine;
    engine.setMasterGainDb (-20.0f); // a freeze tap must never print the Master fader
    engine.prepare (kRate, kBlock);
    engine.setExportTrackTap (0, true);
    engine.setState (std::move (state));
    CHECK (engine.getLastExportTrackTapLatencySamples() == 0);
    engine.play();

    const auto left = renderConcat (engine, 4, 0);
    const auto right = renderConcat (engine, 4, 1);
    CHECK (left.back() == Approx (0.5f).margin (1.0e-4f));
    CHECK (right.back() == Approx (0.5f).margin (1.0e-4f));
}

TEST_CASE ("Multicore dependency levels match the serial graph exactly",
           "[engine][multicore]")
{
    auto makeState = []
    {
        auto state = std::make_unique<EngineState>();
        for (int i = 0; i < 4; ++i)
        {
            TrackVoice source;
            source.outputIndex = 4;
            source.pan = -0.6f + 0.4f * (float) i;
            source.gainDb = -3.0f * (float) i;
            PluginSlot insert;
            insert.instance = std::make_shared<MidiCaptureProcessor> (false);
            insert.stage = PluginStage::audiofx;
            source.plugins.push_back (std::move (insert));
            if (i < 2)
                source.sends.push_back (SendTap { 4, i == 0 ? -6.0f : -9.0f,
                                                  i == 0, 0.15f, {} });
            ClipVoice clip;
            clip.sample = makeDc (3.0, 0.15f * (float) (i + 1));
            clip.lengthSeconds = 3.0;
            source.clips.push_back (std::move (clip));
            state->tracks.push_back (std::move (source));
        }

        TrackVoice bus;
        bus.outputIndex = -1;
        bus.gainDb = -2.0f;
        state->tracks.push_back (std::move (bus));
        state->renderOrder = { 0, 1, 2, 3, 4 };
        state->renderLevels = { { 0, 1, 2, 3 }, { 4 } };
        return state;
    };

    PlaybackEngine serial;
    serial.setMulticoreRenderingEnabled (false);
    serial.setMasterGainDb (0.0f);
    serial.prepare (kRate, kBlock);
    serial.setState (makeState());
    serial.play();

    PlaybackEngine parallel;
    parallel.setMasterGainDb (0.0f);
    parallel.prepare (kRate, kBlock);
    parallel.setState (makeState());
    parallel.play();

    const auto serialLeft = renderConcat (serial, 12, 0);
    const auto parallelLeft = renderConcat (parallel, 12, 0);
    REQUIRE (parallelLeft.size() == serialLeft.size());
    for (size_t i = 0; i < serialLeft.size(); ++i)
        CHECK (parallelLeft[i] == Approx (serialLeft[i]).margin (1.0e-7f));

    if (parallel.getRenderWorkerCount() > 0)
        CHECK (parallel.getLastParallelNodeCount() == 4);
}

TEST_CASE ("Consecutive two-track render levels keep the serial output across callbacks",
           "[engine][multicore]")
{
    auto makeState = []
    {
        auto state = std::make_unique<EngineState>();
        for (int index = 0; index < 2; ++index)
        {
            TrackVoice source;
            source.outputIndex = index + 2;
            source.pan = index == 0 ? -0.4f : 0.25f;
            PluginSlot insert;
            insert.instance = std::make_shared<MidiCaptureProcessor> (false);
            source.plugins.push_back (std::move (insert));
            ClipVoice clip;
            clip.sample = makeDc (2.0, 0.2f + (float) index * 0.1f);
            clip.lengthSeconds = 2.0;
            source.clips.push_back (std::move (clip));
            state->tracks.push_back (std::move (source));
        }
        for (int index = 0; index < 2; ++index)
        {
            TrackVoice bus;
            bus.outputIndex = 4;
            bus.gainDb = -3.0f * (float) (index + 1);
            state->tracks.push_back (std::move (bus));
        }
        TrackVoice masterBus;
        masterBus.outputIndex = -1;
        state->tracks.push_back (std::move (masterBus));
        state->renderOrder = { 0, 1, 2, 3, 4 };
        state->renderLevels = { { 0, 1 }, { 2, 3 }, { 4 } };
        return state;
    };

    PlaybackEngine serial;
    serial.setMulticoreRenderingEnabled (false);
    serial.setMasterGainDb (0.0f);
    serial.prepare (kRate, kBlock);
    serial.setState (makeState());
    serial.play();

    PlaybackEngine parallel;
    parallel.setMasterGainDb (0.0f);
    parallel.prepare (kRate, kBlock);
    parallel.setState (makeState());
    parallel.play();

    juce::AudioBuffer<float> expected (2, kBlock), actual (2, kBlock);
    for (int block = 0; block < 64; ++block)
    {
        serial.process (expected);
        parallel.process (actual);
        for (int channel = 0; channel < 2; ++channel)
            for (int sample = 0; sample < kBlock; ++sample)
                CHECK (actual.getSample (channel, sample)
                    == Approx (expected.getSample (channel, sample)).margin (1.0e-7f));
    }
    if (parallel.getRenderWorkerCount() > 0)
        CHECK (parallel.getLastParallelNodeCount() == 4);
}

TEST_CASE ("Multicore graph throughput benchmark", "[.benchmark][engine][multicore]")
{
    auto run = [] (bool multicore)
    {
        auto state = std::make_unique<EngineState>();
        std::vector<int> level;
        for (int i = 0; i < 8; ++i)
        {
            TrackVoice track;
            track.outputIndex = -1;
            ClipVoice clip;
            clip.sample = makeDc (2.0, 0.1f + 0.01f * (float) i);
            clip.lengthSeconds = 2.0;
            track.clips.push_back (std::move (clip));
            PluginSlot insert;
            insert.instance = std::make_shared<GraphLoadProcessor>();
            track.plugins.push_back (std::move (insert));
            state->tracks.push_back (std::move (track));
            state->renderOrder.push_back (i);
            level.push_back (i);
        }
        state->renderLevels.push_back (std::move (level));

        PlaybackEngine engine;
        engine.setMulticoreRenderingEnabled (multicore);
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (state));
        engine.play();
        juce::AudioBuffer<float> block (2, kBlock);

        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 40; ++i)
            engine.process (block);
        const auto elapsed = std::chrono::duration<double, std::milli> (
            std::chrono::steady_clock::now() - start).count();
        return std::pair { elapsed, block.getSample (0, kBlock - 1) };
    };

    const auto serial = run (false);
    const auto parallel = run (true);
    std::cout << "graph benchmark: serial=" << serial.first
              << " ms, multicore=" << parallel.first
              << " ms, speedup=" << serial.first / parallel.first << "x\n";
    CHECK (parallel.second == Approx (serial.second).margin (1.0e-7f));
}

TEST_CASE ("External sidechain reaches a plugin auxiliary input",
           "[engine][plugins][sidechain]")
{
    auto state = std::make_unique<EngineState>();

    TrackVoice key;
    key.outputIndex = -1;
    ClipVoice keyClip;
    keyClip.sample = makeDc (5.0, 0.5f);
    keyClip.lengthSeconds = 5.0;
    key.clips.push_back (std::move (keyClip));
    state->tracks.push_back (std::move (key));

    TrackVoice target;
    target.outputIndex = -1;
    ClipVoice targetClip;
    targetClip.sample = makeDc (5.0, 1.0f);
    targetClip.lengthSeconds = 5.0;
    target.clips.push_back (std::move (targetClip));

    PluginSlot slot;
    slot.instance = std::make_shared<KeyMuteProcessor>();
    slot.sidechainSourceIndex = 0;
    slot.sidechainChannels = 2;
    slot.pluginBufferChannels = 4;
    target.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (target));
    state->renderOrder = { 0, 1 };   // key dependency is upstream-first
    state->renderLevels = { { 0 }, { 1 } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();

    const auto left = renderConcat (engine, 2, 0);
    // The target (1.0) is muted by the key; only the 0.5 key track reaches the
    // master, through the track's centre-pan gain.
    CHECK (left[kBlock] == Approx (0.5f * kCentre).margin (0.01f));
}

TEST_CASE ("Duck receives the real engine key without bleeding it into the insert",
           "[engine][plugins][sidechain][duck]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto duck = std::make_shared<dishsoap::DuckProcessor>();
    auto layout = duck->getBusesLayout();
    layout.inputBuses.set (1, juce::AudioChannelSet::stereo());
    REQUIRE (duck->setBusesLayout (layout));
    auto* mode = duck->apvts.getParameter ("mode");
    mode->setValueNotifyingHost (mode->convertTo0to1 (0));
    duck->prepareToPlay (kRate, kBlock);
    auto state = std::make_unique<EngineState>();
    state->tracks.resize (2);
    for (int index = 0; index < 2; ++index)
    {
        auto& track = state->tracks[(size_t) index];
        track.outputIndex = -1;
        ClipVoice clip; clip.sample = makeDc (5.0, index == 0 ? .5f : 1.0f);
        clip.lengthSeconds = 5.0; track.clips.push_back (std::move (clip));
    }
    PluginSlot slot; slot.instance = duck; slot.sidechainSourceIndex = 0;
    slot.sidechainChannels = 2; slot.pluginBufferChannels = 4;
    state->tracks[1].plugins.push_back (std::move (slot));
    state->renderOrder = { 0, 1 }; state->renderLevels = { { 0 }, { 1 } };
    PlaybackEngine engine; engine.setMasterGainDb (0); engine.prepare (kRate, kBlock);
    engine.setState (std::move (state)); engine.play();
    const auto audio = renderConcat (engine, 100, 0);
    CHECK (duck->uiKeyConnected.load());
    // The engine supplies the post-fader/pan key, not the raw 0.5 clip. At
    // centre pan it requests about 11.23 dB (below Duck's 12 dB depth cap).
    const float keyLevel = .5f * kCentre;
    const float reduction = .75f * (juce::Decibels::gainToDecibels (keyLevel) + 24.0f);
    CHECK (audio.back() == Catch::Approx (keyLevel + kCentre * juce::Decibels::decibelsToGain (-reduction)).margin (.002f));
}

TEST_CASE ("Worker-backed sidechain receives the flattened key buses",
           "[engine][plugins][sidechain][sandbox]")
{
    auto proxy = std::make_shared<SidechainRenderProxy>();
    auto state = std::make_unique<EngineState>();

    TrackVoice key;
    key.outputIndex = -1;
    ClipVoice keyClip;
    keyClip.sample = makeDc (5.0, 0.5f);
    keyClip.lengthSeconds = 5.0;
    key.clips.push_back (std::move (keyClip));
    state->tracks.push_back (std::move (key));

    TrackVoice target;
    target.outputIndex = -1;
    ClipVoice targetClip;
    targetClip.sample = makeDc (5.0, 1.0f);
    targetClip.lengthSeconds = 5.0;
    target.clips.push_back (std::move (targetClip));
    PluginSlot slot;
    slot.renderProxy = proxy;
    slot.sidechainSourceIndex = 0;
    slot.sidechainChannels = 2;
    slot.pluginBufferChannels = 4;
    target.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (target));
    state->renderOrder = { 0, 1 };
    state->renderLevels = { { 0 }, { 1 } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    const auto left = renderConcat (engine, 2, 0);

    CHECK (proxy->channelsSeen == 4);
    CHECK (proxy->keyLeft == Approx (0.5f * kCentre).margin (0.001f));
    CHECK (proxy->keyRight == Approx (0.5f * kCentre).margin (0.001f));
    CHECK (left[kBlock] == Approx (0.5f * kCentre).margin (0.01f));
}

TEST_CASE ("Instrument auxiliary outputs feed independent mixer tracks",
           "[engine][plugins][multiout]")
{
    auto state = std::make_unique<EngineState>();

    TrackVoice instrument;
    instrument.isMidi = true;
    instrument.audible = true;
    PluginSlot slot;
    slot.instance = std::make_shared<MultiOutProcessor>();
    slot.stage = PluginStage::instrument;
    slot.pluginBufferChannels = 4;
    slot.outputRoutes.push_back ({ 1, 2, 2 });
    instrument.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (instrument));

    TrackVoice auxStrip;
    auxStrip.outputIndex = -1;
    state->tracks.push_back (std::move (auxStrip));
    state->renderOrder = { 0, 1 };
    state->renderLevels = { { 0 }, { 1 } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();

    const auto left = renderConcat (engine, 3, 0);
    CHECK (left[2 * kBlock] == Approx (0.8f * kCentre).margin (0.01f));
}

TEST_CASE ("Worker-backed instrument routes MIDI and auxiliary outputs",
           "[engine][plugins][multiout][sandbox]")
{
    auto proxy = std::make_shared<MultiOutRenderProxy>();
    auto state = std::make_unique<EngineState>();

    TrackVoice instrument;
    instrument.isMidi = true;
    instrument.audible = true;
    instrument.notes.push_back ({ 0.0, 0.25, 60, 0.8f });
    PluginSlot slot;
    slot.instance = std::make_shared<MultiOutProcessor>(); // control/metadata owner
    slot.renderProxy = proxy;
    slot.stage = PluginStage::instrument;
    slot.pluginBufferChannels = 4;
    slot.outputRoutes.push_back ({ 1, 2, 2 });
    instrument.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (instrument));

    TrackVoice auxStrip;
    auxStrip.outputIndex = -1;
    state->tracks.push_back (std::move (auxStrip));
    state->renderOrder = { 0, 1 };
    state->renderLevels = { { 0 }, { 1 } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    const auto left = renderConcat (engine, 3, 0);

    CHECK (proxy->channelsSeen == 4);
    CHECK (proxy->midiEventsSeen > 0);
    CHECK (left[2 * kBlock] == Approx (0.8f * kCentre).margin (0.01f));
}

TEST_CASE ("Worker-backed audio effects route isolated auxiliary outputs",
           "[engine][plugins][multiout][sandbox]")
{
    auto firstProxy = std::make_shared<AuxEffectRenderProxy> (0.3f);
    auto secondProxy = std::make_shared<AuxEffectRenderProxy> (0.7f);
    auto state = std::make_unique<EngineState>();

    TrackVoice owner;
    owner.outputIndex = -1;
    ClipVoice source;
    source.sample = makeDc (5.0, 0.25f);
    source.lengthSeconds = 5.0;
    owner.clips.push_back (std::move (source));

    PluginSlot first;
    first.renderProxy = firstProxy;
    first.stage = PluginStage::audiofx;
    first.pluginBufferChannels = 4;
    first.outputRoutes.push_back ({ 1, 2, 2, 0 });
    owner.plugins.push_back (std::move (first));

    PluginSlot second;
    second.renderProxy = secondProxy;
    second.stage = PluginStage::audiofx;
    second.pluginBufferChannels = 4;
    second.outputRoutes.push_back ({ 2, 2, 2, 2 });
    owner.plugins.push_back (std::move (second));
    state->tracks.push_back (std::move (owner));

    TrackVoice firstAux;
    firstAux.outputIndex = -1;
    state->tracks.push_back (std::move (firstAux));
    TrackVoice secondAux;
    secondAux.outputIndex = -1;
    state->tracks.push_back (std::move (secondAux));
    state->renderOrder = { 0, 1, 2 };
    state->renderLevels = { { 0 }, { 1, 2 } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    const auto left = renderConcat (engine, 3, 0);

    CHECK (firstProxy->channelsSeen == 4);
    CHECK (firstProxy->inputSeen == Approx (0.25f).margin (0.001f));
    CHECK (secondProxy->channelsSeen == 4);
    CHECK (left[2 * kBlock] == Approx (1.0f * kCentre).margin (0.01f));
}

TEST_CASE ("MIDI-aware audio inserts receive the post-instrument note stream",
           "[engine][plugins][midi]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    track.notes.push_back ({ 0.0, 0.25, 60, 0.8f });

    auto instrument = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot instrumentSlot;
    instrumentSlot.instance = instrument;
    instrumentSlot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrumentSlot));

    auto insert = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot insertSlot;
    insertSlot.instance = insert;
    insertSlot.stage = PluginStage::audiofx;
    track.plugins.push_back (std::move (insertSlot));

    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    CHECK (instrument->sawNoteOn);
    CHECK (insert->sawNoteOn);
}

TEST_CASE ("Audio inserts still receive the notes after plug-ins that empty the MIDI buffer",
           "[engine][plugins][midi]")
{
    // The Vocoder stayed on its Drone Note under every hosted instrument: the
    // engine passed one buffer down the chain and the instrument emptied it.
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    track.notes.push_back ({ 0.0, (double) kBlock / kRate, 60, 0.8f });
    track.notes.push_back ({ 0.0, (double) kBlock / kRate, 67, 0.6f });

    std::vector<std::shared_ptr<MidiCaptureProcessor>> chain;
    const auto add = [&] (PluginStage stage, bool acceptsMidi)
    {
        auto processor = std::make_shared<MidiCaptureProcessor> (acceptsMidi);
        processor->clearsMidi = true;
        PluginSlot slot;
        slot.instance = processor;
        slot.stage = stage;
        track.plugins.push_back (std::move (slot));
        chain.push_back (std::move (processor));
    };
    add (PluginStage::instrument, true);
    add (PluginStage::audiofx, true);    // such as the Vocoder
    add (PluginStage::audiofx, false);   // an ordinary effect hears no notes
    add (PluginStage::audiofx, true);    // such as the Resonator, after another MIDI insert

    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    for (const size_t index : { (size_t) 0, (size_t) 1, (size_t) 3 })
    {
        CAPTURE (index);
        CHECK (chain[index]->noteOnCount == 2);
        CHECK (chain[index]->noteOnOffset == 0);
    }
    CHECK (chain[2]->noteOnCount == 0);

    // The releases arrive too, so no carrier note is left hanging.
    for (int i = 0; i < 3; ++i)
        engine.process (block);
    for (const size_t index : { (size_t) 0, (size_t) 1, (size_t) 3 })
    {
        CAPTURE (index);
        CHECK (chain[index]->sawNoteOff);
        CHECK (chain[index]->noteOnCount == 2);
    }
    CHECK_FALSE (chain[2]->sawNoteOff);
}

TEST_CASE ("Rapid keyboard chord changes reach the instrument in order without dropped releases",
           "[engine][plugins][midi][musical-typing]")
{
    struct KeyboardInput final : juce::MidiKeyboardState::Listener
    {
        explicit KeyboardInput (PlaybackEngine& target) : engine (target) {}
        void handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity) override
        { engine.pushLiveEvent (note, velocity, true, channel); }
        void handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float) override
        { engine.pushLiveEvent (note, 0.0f, false, channel); }
        PlaybackEngine& engine;
    };

    for (const int blockSize : { 64, 512 })
    {
        CAPTURE (blockSize);
        auto instrument = std::make_shared<MidiCaptureProcessor> (true);
        auto state = std::make_unique<EngineState>();
        state->tracks.resize (1);
        state->tracks[0].isMidi = true;
        PluginSlot slot;
        slot.instance = instrument;
        slot.stage = PluginStage::instrument;
        state->tracks[0].plugins.push_back (std::move (slot));
        state->renderOrder = { 0 };

        PlaybackEngine engine;
        engine.prepare (44100.0, blockSize);
        engine.setState (std::move (state));
        engine.setLiveTargetTrack (0);
        KeyboardInput input (engine);
        juce::MidiKeyboardState keyboard;
        keyboard.addListener (&input);
        juce::AudioBuffer<float> audio (2, blockSize);
        const std::array<std::array<int, 3>, 3> chords {{{ 60, 64, 67 }, { 62, 65, 69 }, { 62, 67, 74 }}};
        std::array<int, 3> previous {{ -1, -1, -1 }};

        // Several complete chord transitions between callbacks exercise short
        // taps, repeated pitches and a FIFO that wraps many times.
        for (int batch = 0; batch < 128; ++batch)
        {
            std::vector<juce::MidiMessage> expected;
            for (int change = 0; change < 4; ++change)
            {
                for (const int note : previous)
                    if (note >= 0)
                    {
                        keyboard.noteOff (1, note, 0.0f);
                        expected.push_back (juce::MidiMessage::noteOff (1, note));
                    }
                const auto& chord = chords[(size_t) ((batch * 4 + change) % 3)];
                for (const int note : chord)
                {
                    keyboard.noteOn (1, note, 0.8f);
                    expected.push_back (juce::MidiMessage::noteOn (1, note, 0.8f));
                }
                previous = chord;
            }
            engine.process (audio);
            REQUIRE (instrument->capturedNotes.size() == expected.size());
            for (size_t event = 0; event < expected.size(); ++event)
            {
                CHECK (instrument->capturedNotes[event].getNoteNumber() == expected[event].getNoteNumber());
                CHECK (instrument->capturedNotes[event].isNoteOn() == expected[event].isNoteOn());
            }
            REQUIRE_FALSE (engine.hadLiveOverflow());
        }
        keyboard.allNotesOff (1);
        engine.process (audio);
        REQUIRE (instrument->capturedNotes.size() == 3);
        for (const auto& message : instrument->capturedNotes)
            CHECK (message.isNoteOff());
        engine.process (audio);
        CHECK (instrument->capturedNotes.empty());
        keyboard.removeListener (&input);
    }
}

TEST_CASE ("Worker-backed MIDI effect transforms notes before the instrument",
           "[engine][plugins][midi][sandbox]")
{
    auto proxy = std::make_shared<MidiTransposeRenderProxy>();
    auto instrument = std::make_shared<MidiCaptureProcessor> (true);
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    track.notes.push_back ({ 0.0, 0.25, 60, 0.8f });

    PluginSlot midiSlot;
    midiSlot.renderProxy = proxy;
    midiSlot.stage = PluginStage::midifx;
    track.plugins.push_back (std::move (midiSlot));

    PluginSlot instrumentSlot;
    instrumentSlot.instance = instrument;
    instrumentSlot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrumentSlot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    CHECK (proxy->processCalls == 1);
    CHECK (proxy->channelsSeen == 2);
    CHECK (instrument->sawNoteOn);
    CHECK (instrument->lastNote == 72);
}

TEST_CASE ("Offline MIDI probe is sample accurate and owns the source arrangement",
           "[engine][plugins][autosampler]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    // This note would overwrite the capture processor's last-note fields if
    // the probe did not suppress the selected track's arrangement.
    track.notes.push_back ({ (kBlock + 300.0) / kRate, 0.1, 40, 0.5f });

    auto midiFx = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot midiSlot;
    midiSlot.instance = midiFx;
    midiSlot.stage = PluginStage::midifx;
    track.plugins.push_back (std::move (midiSlot));

    auto instrument = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot instrumentSlot;
    instrumentSlot.instance = instrument;
    instrumentSlot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrumentSlot));

    auto insert = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot insertSlot;
    insertSlot.instance = insert;
    insertSlot.stage = PluginStage::audiofx;
    track.plugins.push_back (std::move (insertSlot));

    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.setOfflineMidiProbe (0, 73, 0.75f, kBlock + 100, 2 * kBlock + 73);
    engine.seekSeconds ((double) kBlock / kRate);
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);
    CHECK (midiFx->sawNoteOn);
    CHECK (instrument->sawNoteOn);
    CHECK (insert->sawNoteOn);
    CHECK (instrument->lastNote == 73);
    CHECK (instrument->noteOnOffset == 100);
    CHECK (instrument->lastVelocity == Approx (95.0f / 127.0f).margin (0.0001f));

    engine.process (block);
    CHECK (instrument->sawNoteOff);
    CHECK (instrument->noteOffOffset == 73);
    CHECK (insert->sawNoteOff);

    engine.stop();
    engine.clearOfflineMidiProbe();
    engine.seekSeconds ((double) kBlock / kRate);
    engine.play();
    engine.process (block);
    CHECK (instrument->lastNote == 40);
    CHECK (instrument->noteOnOffset == 300);
}

TEST_CASE ("Live MPE preserves member channels and configures the instrument",
           "[engine][plugins][mpe]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    track.mpeConfig = 1u | (4u << 2u) | (48u << 7u);
    for (const auto metadata : juce::MPEMessages::setLowerZone (4, 48, 2))
        track.mpeSetup.push_back (metadata.getMessage());

    auto instrument = std::make_shared<MidiCaptureProcessor> (true);
    PluginSlot instrumentSlot;
    instrumentSlot.instance = instrument;
    instrumentSlot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrumentSlot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.setLiveTargetTrack (0);
    engine.pushLiveMessage (juce::MidiMessage::noteOn (3, 67, 0.8f));
    engine.pushLiveMessage (juce::MidiMessage::pitchWheel (3, 12000));

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block); // stopped transport still monitors through the plugin

    CHECK (instrument->sawMpeRpn);
    CHECK (instrument->sawNoteOn);
    CHECK (instrument->lastNoteChannel == 3);
    CHECK (instrument->sawPitchWheel);
    CHECK (instrument->lastExpressionChannel == 3);
}

TEST_CASE ("Stopped live instruments traverse track and master effects",
           "[engine][plugins][live]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;

    auto instrument = std::make_shared<MidiCaptureProcessor> (true);
    instrument->outputLevel = 0.8f;
    PluginSlot instrumentSlot;
    instrumentSlot.instance = instrument;
    instrumentSlot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrumentSlot));

    auto trackEffect = std::make_shared<TestRenderProxy> (0, 0.25f);
    PluginSlot effectSlot;
    effectSlot.renderProxy = trackEffect;
    effectSlot.stage = PluginStage::audiofx;
    track.plugins.push_back (std::move (effectSlot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    auto masterEffect = std::make_shared<TestRenderProxy> (0, 0.5f);
    PluginSlot masterSlot;
    masterSlot.renderProxy = masterEffect;
    masterSlot.stage = PluginStage::audiofx;
    state->masterPlugins.push_back (std::move (masterSlot));

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.setLiveTargetTrack (0);
    engine.pushLiveMessage (juce::MidiMessage::noteOn (1, 60, 0.8f));

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block); // transport deliberately remains stopped

    CHECK (instrument->sawNoteOn);
    CHECK (trackEffect->processCalls == 1);
    CHECK (masterEffect->processCalls == 1);
    CHECK (block.getSample (0, kBlock - 1)
           == Approx (0.8f * 0.25f * kCentre * 0.5f).margin (1.0e-4f));
}

TEST_CASE ("A stopped transport is silent")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f)));
    // note: not calling play()

    CHECK (maxAbs (renderConcat (engine, 4, 0)) == Approx (0.0f).margin (1e-6));
}

TEST_CASE ("An empty project plays silence")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::make_unique<EngineState>());
    engine.play();

    CHECK (maxAbs (renderConcat (engine, 4, 0)) == Approx (0.0f).margin (1e-6));
}

TEST_CASE ("A DC clip plays at the constant-power centre level")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f)));   // centre, unity
    engine.play();

    auto left = renderConcat (engine, 4, 0);
    // Past the very first samples, a 1.0 DC source at centre/unity/0 dB master
    // should sit at cos(π/4).
    CHECK (left[kBlock] == Approx (kCentre).margin (0.01f));
}

TEST_CASE ("Clip-local gain and pan automation shape audio before the track strip")
{
    SECTION ("gain envelope replaces static clip trim")
    {
        auto state = oneClip (makeDc (5.0, 1.0f));
        state->tracks[0].clips[0].gain = 0.1f; // envelope is the absolute clip gain
        state->tracks[0].clips[0].gainAuto = {
            { 0.0, -6.0f, 0.0f }, { 5.0, -6.0f, 0.0f }
        };
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (state));
        engine.play();
        const auto left = renderConcat (engine, 4, 0);
        CHECK (left[kBlock]
               == Approx (kCentre * juce::Decibels::decibelsToGain (-6.0f)).margin (0.01f));
    }

    SECTION ("pan envelope is clip-local balance")
    {
        auto state = oneClip (makeDc (5.0, 1.0f));
        state->tracks[0].clips[0].panAuto = {
            { 0.0, -1.0f, 0.0f }, { 5.0, -1.0f, 0.0f }
        };
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (state));
        engine.play();
        const auto left = renderConcat (engine, 4, 0);
        CHECK (left[kBlock] == Approx (kCentre).margin (0.01f));

        engine.seekSeconds (0.0);
        const auto right = renderConcat (engine, 4, 1);
        CHECK (right[kBlock] == Approx (0.0f).margin (0.001f));
    }
}

TEST_CASE ("Automation trim adds to the base gain and pan curves")
{
    auto state = oneClip (makeDc (5.0, 1.0f));
    state->tracks[0].gainAuto = { { 0.0, 0.0f, 0.0f } };
    state->tracks[0].gainTrimAuto = { { 0.0, -6.0f, 0.0f } };
    state->tracks[0].panAuto = { { 0.0, -0.5f, 0.0f } };
    state->tracks[0].panTrimAuto = { { 0.0, 0.5f, 0.0f } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();

    juce::AudioBuffer<float> buffer (2, kBlock);
    for (int block = 0; block < 12; ++block)
        engine.process (buffer);

    const float expected = kCentre * juce::Decibels::decibelsToGain (-6.0f);
    CHECK (buffer.getSample (0, 100) == Approx (expected).margin (0.02f));
    CHECK (buffer.getSample (1, 100) == Approx (expected).margin (0.02f));
}

TEST_CASE ("Constant-power pan law: hard left silences the right")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f), -1.0f));   // hard left
    engine.play();

    // Pan ramps over ~30 ms; render past it and read a settled block.
    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 40; ++b) engine.process (buf);

    CHECK (buf.getSample (0, 100) == Approx (1.0f).margin (0.02f));   // L: full
    CHECK (buf.getSample (1, 100) == Approx (0.0f).margin (0.02f));   // R: silent
}

TEST_CASE ("Track macro modulation applies its per-target curve above the static gain")
{
    auto state = oneClip (makeDc (5.0, 0.2f));
    Modulator macro;
    macro.source = dsp::TrackModSource::macro;
    macro.macroValue = 0.5f;
    macro.bipolar = false;
    ModRoute route;
    route.dest = ModRoute::Dest::trackGain;
    route.depth = 0.5f;
    route.curve = dsp::ModResponseCurve::easeIn;
    macro.routes.push_back (route);
    state->tracks[0].modulators.push_back (macro);

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();

    juce::AudioBuffer<float> buffer (2, kBlock);
    for (int block = 0; block < 40; ++block)
        engine.process (buffer);

    // ease-in(0.5) = 0.25; depth 0.5 over the ±12 dB gain range = +1.5 dB.
    const float expected = 0.2f * kCentre * juce::Decibels::decibelsToGain (1.5f);
    CHECK (buffer.getSample (0, 100) == Approx (expected).margin (0.003f));
    CHECK (buffer.getSample (1, 100) == Approx (expected).margin (0.003f));
}

TEST_CASE ("Worker-backed slot follows the same automation, playhead and render path")
{
    auto trackProxy = std::make_shared<TestRenderProxy> (640, 1.0f);
    auto masterProxy = std::make_shared<TestRenderProxy> (256, 0.5f);
    auto state = oneClip (makeDc (1.0, 0.4f));

    PluginSlot insert;
    insert.renderProxy = trackProxy;
    insert.stage = PluginStage::audiofx;
    PluginParamAuto automation;
    automation.paramIndex = 0;
    automation.baseValue = 0.25f;
    automation.points.push_back ({ 0.0, 0.25f, 0.0f });
    insert.paramAutos.push_back (std::move (automation));
    state->tracks[0].plugins.push_back (std::move (insert));

    PluginSlot master;
    master.renderProxy = masterProxy;
    master.stage = PluginStage::audiofx;
    state->masterPlugins.push_back (std::move (master));
    state->masterOutputLatencySamples = 896;

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setExportTrackTap (0, false);
    engine.setState (std::move (state));
    CHECK (engine.getLastExportTrackTapLatencySamples() == 640);
    engine.setExportTrackTap (-1, false);
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);
    const float expected = 0.4f * kCentre * 0.25f * 0.5f;
    CHECK (block.getSample (0, 100) == Approx (expected).margin (1.0e-5f));
    CHECK (block.getSample (1, 100) == Approx (expected).margin (1.0e-5f));
    CHECK (trackProxy->processCalls == 1);
    CHECK (trackProxy->parameterWrites == 1);
    CHECK (trackProxy->value == Approx (0.25f));
    CHECK (trackProxy->lastBpm == Approx (120.0));
    CHECK (trackProxy->lastPpq == Approx (0.0));
    CHECK (masterProxy->processCalls == 1);
}

TEST_CASE ("Master fixed-slot automation applies a static base plus trim")
{
    auto proxy = std::make_shared<TestRenderProxy> (0, 1.0f);
    auto state = oneClip (makeDc (1.0, 0.4f));
    PluginSlot slot;
    slot.renderProxy = proxy;
    PluginParamAuto automation;
    automation.paramIndex = 0;
    automation.baseValue = 0.5f;
    automation.trimPoints.push_back ({ 0.0, 0.2f, 0.0f });
    slot.paramAutos.push_back (std::move (automation));
    state->masterPlugins.push_back (std::move (slot));

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    CHECK (proxy->value == Approx (0.7f));
    CHECK (block.getSample (0, 100)
           == Approx (0.4f * kCentre * 0.7f).margin (1.0e-5f));
}

TEST_CASE ("Offline rendering prepares each worker pass and fails closed")
{
    auto proxy = std::make_shared<TestRenderProxy> (0, 0.5f);
    auto state = oneClip (makeDc (1.0, 0.4f));
    PluginSlot slot;
    slot.renderProxy = proxy;
    slot.stage = PluginStage::audiofx;
    state->tracks[0].plugins.push_back (std::move (slot));

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));

    const auto first = renderProject (engine, kRate, kBlock, 0.05, false);
    CHECK_FALSE (engine.didOfflinePluginFail());
    CHECK (proxy->offlinePreparations == 1);
    CHECK (proxy->lastOfflineSerial > 0);
    CHECK (proxy->processCalls > 1);
    CHECK (first.getMagnitude (0, 0, first.getNumSamples()) > 0.01f);

    const auto previousSerial = proxy->lastOfflineSerial;
    renderProject (engine, kRate, kBlock, 0.02, false);
    CHECK (proxy->offlinePreparations == 2);
    CHECK (proxy->lastOfflineSerial > previousSerial);

    proxy->failProcessing = true;
    renderProject (engine, kRate, kBlock, 0.02, false);
    CHECK (engine.didOfflinePluginFail());
}

TEST_CASE ("Hosted parameters sum every modulation source against one base value")
{
    auto processor = std::make_shared<PresetValidationProcessor>();
    auto state = oneClip (makeDc (1.0, 0.1f));
    PluginSlot plugin;
    plugin.instance = processor;
    plugin.stage = PluginStage::audiofx;
    state->tracks[0].plugins.push_back (plugin);

    for (const float depth : { 0.1f, 0.2f })
    {
        Modulator macro;
        macro.source = dsp::TrackModSource::macro;
        macro.macroValue = 1.0f;
        macro.bipolar = false;
        ModRoute route;
        route.dest = ModRoute::Dest::pluginParam;
        route.pluginIndex = 0;
        route.paramIndex = 0;
        route.baseValue = 0.5f;
        route.depth = depth;
        macro.routes.push_back (route);
        state->tracks[0].modulators.push_back (macro);
    }

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.play();
    juce::AudioBuffer<float> buffer (2, kBlock);
    engine.process (buffer);

    REQUIRE_FALSE (processor->getParameters().isEmpty());
    CHECK (processor->getParameters()[0]->getValue() == Approx (0.8f));
}

TEST_CASE ("Bypassed fixed-channel slots are sample-exact and contribute no latency")
{
    auto dryState = oneClip (makeDc (1.0, 0.37f));
    auto bypassedState = oneClip (makeDc (1.0, 0.37f));
    auto processor = std::make_shared<TestRenderProxy> (kBlock, 0.1f);
    PluginSlot fixedModule;
    fixedModule.renderProxy = processor;
    fixedModule.stage = PluginStage::audiofx;
    fixedModule.bypassed = true;
    bypassedState->tracks[0].plugins.push_back (std::move (fixedModule));

    PlaybackEngine dry, bypassed;
    for (auto* engine : { &dry, &bypassed })
    {
        engine->setMasterGainDb (0.0f);
        engine->prepare (kRate, kBlock);
    }
    dry.setState (std::move (dryState));
    bypassed.setState (std::move (bypassedState));
    dry.play();
    bypassed.play();

    juce::AudioBuffer<float> dryBlock (2, kBlock), bypassedBlock (2, kBlock);
    dry.process (dryBlock);
    bypassed.process (bypassedBlock);
    CHECK (processor->processCalls == 0);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < kBlock; ++sample)
            CHECK (bypassedBlock.getSample (channel, sample)
                   == Approx (dryBlock.getSample (channel, sample)).margin (0.0f));
}

TEST_CASE ("Hosted editor teardown clears the processor registration before deletion")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    EqProcessor processor;
    for (int pass = 0; pass < 2; ++pass)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (
            processor.createEditorAndMakeActive());
        REQUIRE (editor != nullptr);
        REQUIRE (processor.getActiveEditor() == editor.get());
        releaseHostedEditor (editor);
        CHECK (editor == nullptr);
        CHECK (processor.getActiveEditor() == nullptr);
    }

    std::unique_ptr<juce::AudioProcessorEditor> generic (
        new juce::GenericAudioProcessorEditor (processor));
    releaseHostedEditor (generic);
    CHECK (generic == nullptr);
    CHECK (processor.getActiveEditor() == nullptr);
}

TEST_CASE ("Flat native EQ is a sample-exact wire")
{
    EqProcessor eq;
    eq.setPlayConfigDetails (2, 2, kRate, kBlock);
    eq.prepareToPlay (kRate, kBlock);
    juce::AudioBuffer<float> buffer (2, kBlock), expected (2, kBlock);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < kBlock; ++sample)
        {
            const float value = std::sin ((float) (sample + channel * 17) * 0.071f) * 0.63f;
            buffer.setSample (channel, sample, value);
            expected.setSample (channel, sample, value);
        }
    juce::MidiBuffer midi;
    eq.processBlock (buffer, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < kBlock; ++sample)
            CHECK (buffer.getSample (channel, sample)
                   == Approx (expected.getSample (channel, sample)).margin (0.0f));
}

TEST_CASE ("A real native EQ renders identically in realtime and offline paths")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto makeState = []
    {
        auto state = oneClip (makeDc (0.2, 0.4f));
        auto eq = std::make_shared<EqProcessor>();
        setProcessorParameter (*eq, "b0_gain", 6.0f);
        eq->setPlayConfigDetails (2, 2, kRate, kBlock);
        eq->prepareToPlay (kRate, kBlock);
        PluginSlot slot;
        slot.instance = std::move (eq);
        slot.stage = PluginStage::audiofx;
        state->tracks[0].plugins.push_back (std::move (slot));
        return state;
    };

    PlaybackEngine realtime;
    realtime.setMasterGainDb (0.0f);
    realtime.prepare (kRate, kBlock);
    realtime.setState (makeState());
    realtime.play();
    constexpr int blocks = 10;
    const auto live = renderConcat (realtime, blocks, 0);

    PlaybackEngine offline;
    offline.setMasterGainDb (0.0f);
    offline.prepare (kRate, kBlock);
    offline.setState (makeState());
    const auto bounce = renderProject (
        offline, kRate, kBlock, ((double) blocks * kBlock + 0.25) / kRate, false);
    REQUIRE (bounce.getNumSamples() == (int) live.size());
    for (int sample = 0; sample < bounce.getNumSamples(); ++sample)
        CHECK (bounce.getSample (0, sample)
               == Approx (live[(size_t) sample]).margin (1.0e-6f));
}

TEST_CASE ("Master native-strip automation reaches the processor's DSP, live and offline",
           "[engine][automation][master][export]")
{
    // The native limiter's DSP reads its gain through its
    // AudioProcessorValueTreeState, which only follows a parameter that
    // notifies. A constant +6 dB lane must sound exactly like a static +6 dB,
    // not like no lane (the knob used to move while the sound stayed put).
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    enum class Gain { none, lane, fixed };
    const auto makeState = [] (Gain gain)
    {
        auto state = oneClip (makeDc (1.0, 0.1f));
        auto limiter = std::make_shared<LimiterProcessor>();
        setProcessorParameter (*limiter, "ceiling", 0.0f);
        if (gain == Gain::fixed)
            setProcessorParameter (*limiter, "gain", 6.0f);
        limiter->setPlayConfigDetails (2, 2, kRate, kBlock);
        limiter->prepareToPlay (kRate, kBlock);

        PluginSlot slot;
        if (gain == Gain::lane)
        {
            PluginParamAuto lane;
            const auto& parameters = limiter->getParameters();
            for (int index = 0; index < parameters.size(); ++index)
                if (auto* identified = dynamic_cast<juce::AudioProcessorParameterWithID*> (
                        parameters[index]);
                    identified != nullptr && identified->paramID == "gain")
                    lane.paramIndex = index;
            lane.baseValue = parameters[lane.paramIndex]->getValue();
            lane.points.push_back ({ 0.0, 0.25f, 0.0f });   // 6 dB of a 0..24 dB range
            lane.points.push_back ({ 1.0, 0.25f, 0.0f });
            slot.paramAutos.push_back (std::move (lane));
        }
        state->masterOutputLatencySamples = limiter->getLatencySamples();
        slot.instance = std::move (limiter);
        slot.stage = PluginStage::audiofx;
        state->masterPlugins.push_back (std::move (slot));
        return state;
    };

    constexpr int blocks = 20;
    constexpr int probe = 12 * kBlock;   // well past the lookahead and the gain glide
    const auto live = [&] (Gain gain)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (makeState (gain));
        engine.play();
        return renderConcat (engine, blocks, 0)[(size_t) probe];
    };
    const auto offline = [&] (Gain gain)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (makeState (gain));
        const auto mix = renderProject (engine, kRate, kBlock, (double) blocks * kBlock / kRate,
                                        false);
        return mix.getSample (0, probe);
    };

    const float plusSixDb = juce::Decibels::decibelsToGain (6.0f);
    for (const auto& render : { std::function<float (Gain)> (live),
                                std::function<float (Gain)> (offline) })
    {
        const float none = render (Gain::none);
        REQUIRE (none == Approx (0.1f * kCentre).margin (1.0e-4f));
        CHECK (render (Gain::fixed) == Approx (none * plusSixDb).margin (1.0e-4f));
        CHECK (render (Gain::lane) == Approx (none * plusSixDb).margin (1.0e-4f));
    }
}

TEST_CASE ("Native compressor remains stable across supported rates and block sizes")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0 })
        for (const int blockSize : { 64, 257, 1024 })
        {
            CompressorProcessor compressor;
            setProcessorParameter (compressor, "threshold", -18.0f);
            setProcessorParameter (compressor, "ratio", 2.0f);
            setProcessorParameter (compressor, "attack", 20.0f);
            setProcessorParameter (compressor, "release", 150.0f);
            setProcessorParameter (compressor, "knee", 8.0f);
            setProcessorParameter (compressor, "makeup", 0.0f);
            compressor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
            compressor.prepareToPlay (sampleRate, blockSize);
            CHECK (compressor.getLatencySamples() == (int) std::ceil (sampleRate * 0.005));

            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer midi;
            const int blocks = (int) std::ceil (sampleRate / (double) blockSize);
            float last = 0.0f;
            for (int pass = 0; pass < blocks; ++pass)
            {
                for (int channel = 0; channel < 2; ++channel)
                    juce::FloatVectorOperations::fill (
                        block.getWritePointer (channel), 0.5f, blockSize);
                compressor.processBlock (block, midi);
                last = block.getSample (0, blockSize - 1);
                REQUIRE (std::isfinite (last));
            }
            CHECK (last > 0.20f);
            CHECK (last < 0.34f);
            CHECK (compressor.uiGrDb.load() < -3.0f);
        }
}

TEST_CASE ("Native power transitions restore the same saved state into each fresh processor",
           "[native-power-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (int kind = 0; kind < 3; ++kind)
    {
        CAPTURE (kind);
        auto create = [kind]() -> std::shared_ptr<juce::AudioProcessor>
        {
            if (kind == 0) return std::make_shared<EqProcessor>();
            if (kind == 1) return std::make_shared<CompressorProcessor>();
            return std::make_shared<LimiterProcessor>();
        };
        NativeProcessorRuntime runtime;
        runtime.processor = create();
        setProcessorParameter (*runtime.processor, kind == 0 ? "b0_gain" : "release",
                               kind == 0 ? 3.0f : 80.0f);
        juce::MemoryBlock saved;
        runtime.processor->getStateInformation (saved);
        const auto savedBlob = saved.toBase64Encoding();
        runtime.stateBlob = savedBlob;
        std::vector<float> expected;
        for (auto* parameter : runtime.processor->getParameters())
            expected.push_back (parameter->getValue());

        for (int toggle = 0; toggle < 4; ++toggle)
        {
            CAPTURE (toggle);
            const auto retired = runtime.processor; // like a live engine snapshot
            runtime.sampleRate = 48000.0;
            runtime.blockSize = 512;
            runtime.retireProcessor();
            CHECK (runtime.processor == nullptr);
            CHECK (runtime.stateBlob.isEmpty());
            CHECK (runtime.sampleRate == Catch::Approx (0.0));
            CHECK (runtime.blockSize == 0);
            runtime.processor = create();
            runtime.restoreSavedState (savedBlob);
            CHECK (runtime.stateBlob == savedBlob);
            REQUIRE (runtime.processor->getParameters().size() == (int) expected.size());
            for (int index = 0; index < (int) expected.size(); ++index)
            {
                CHECK (runtime.processor->getParameters()[index]->getValue()
                       == Catch::Approx (expected[(size_t) index]).margin (1.0e-6f));
                CHECK (retired->getParameters()[index]->getValue()
                       == Catch::Approx (expected[(size_t) index]).margin (1.0e-6f));
            }
        }
    }
}

TEST_CASE ("Native limiter respects its ceiling across supported rates and block sizes")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const float ceiling = juce::Decibels::decibelsToGain (-1.0f);
    for (const double sampleRate : { 44100.0, 48000.0, 96000.0 })
        for (const int blockSize : { 64, 257, 1024 })
        {
            LimiterProcessor limiter;
            setProcessorParameter (limiter, "gain", 0.0f);
            setProcessorParameter (limiter, "ceiling", -1.0f);
            setProcessorParameter (limiter, "release", 150.0f);
            limiter.setPlayConfigDetails (2, 2, sampleRate, blockSize);
            limiter.prepareToPlay (sampleRate, blockSize);
            CHECK (limiter.getLatencySamples() > 0);

            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer midi;
            float largest = 0.0f;
            const int blocks = (int) std::ceil (sampleRate * 0.5 / (double) blockSize);
            for (int pass = 0; pass < blocks; ++pass)
            {
                for (int channel = 0; channel < 2; ++channel)
                    juce::FloatVectorOperations::fill (
                        block.getWritePointer (channel), 1.5f, blockSize);
                limiter.processBlock (block, midi);
                largest = juce::jmax (largest, block.getMagnitude (0, blockSize));
                REQUIRE (std::isfinite (largest));
            }
            CHECK (largest <= ceiling + 1.0e-4f);
            CHECK (largest > 0.5f);
            CHECK (limiter.uiGrDb.load() < -1.0f);
        }
}

TEST_CASE ("Hard right silences the left")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f), 1.0f));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 40; ++b) engine.process (buf);

    CHECK (buf.getSample (0, 100) == Approx (0.0f).margin (0.02f));
    CHECK (buf.getSample (1, 100) == Approx (1.0f).margin (0.02f));
}

TEST_CASE ("Fade-in is equal-power (sin curve), not linear, and monotonic")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f), 0.0f, /*fadeIn*/ 0.1));
    engine.play();

    auto left = renderConcat (engine, 40, 0);   // ~426 ms

    const int kMid = (int) (0.05 * kRate);   // halfway through a 0.1 s fade
    const int kEnd = (int) (0.20 * kRate);   // well past it → full level

    // Equal-power: halfway through the fade the level is sin(π/4) of full,
    // i.e. 0.7071 × full. A LINEAR fade would give 0.5 × full — this is the
    // assertion that distinguishes the two.
    CHECK (left[kMid] == Approx (kCentre * kCentre).margin (0.02f));   // ≈ 0.5
    CHECK (left[kEnd] == Approx (kCentre).margin (0.01f));             // ≈ 0.707

    // Monotonic non-decreasing across the fade.
    bool monotonic = true;
    for (int k = 1; k < (int) (0.1 * kRate); ++k)
        if (left[(size_t) k] < left[(size_t) (k - 1)] - 1e-4f)
            monotonic = false;
    CHECK (monotonic);
}

TEST_CASE ("Fade-out mirrors fade-in: monotonic decrease to silence")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    // 0.5 s clip with a 0.1 s fade-out at the end (0.4 s .. 0.5 s).
    engine.setState (oneClip (makeDc (0.5, 1.0f), 0.0f, 0.0, /*fadeOut*/ 0.1));
    engine.play();

    auto left = renderConcat (engine, 60, 0);

    const int kFadeStart = (int) (0.40 * kRate);
    const int kFadeMid   = (int) (0.45 * kRate);
    const int kFadeEnd   = (int) (0.499 * kRate);

    CHECK (left[kFadeStart] == Approx (kCentre).margin (0.02f));         // full
    CHECK (left[kFadeMid]   == Approx (kCentre * kCentre).margin (0.03f)); // ≈ 0.5
    CHECK (std::abs (left[kFadeEnd]) < 0.05f);                            // ~silent

    bool monotonic = true;
    for (int k = kFadeStart + 1; k < kFadeEnd; ++k)
        if (left[(size_t) k] > left[(size_t) (k - 1)] + 1e-4f)
            monotonic = false;
    CHECK (monotonic);
}

TEST_CASE ("Master gain scales the output")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (-6.0f);          // ≈ 0.501 linear
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f)));
    engine.play();

    auto left = renderConcat (engine, 4, 0);
    CHECK (left[kBlock] == Approx (kCentre * juce::Decibels::decibelsToGain (-6.0f))
                               .margin (0.01f));
}

TEST_CASE ("Master gain automation and Trim drive the final fader")
{
    auto state = oneClip (makeDc (2.0, 1.0f));
    state->masterGainAuto = { { 0.0, -12.0f, 0.0f }, { 1.0, 0.0f, 0.0f } };
    state->masterGainTrimAuto = { { 0.0, 3.0f, 0.0f } };

    PlaybackEngine engine;
    engine.setMasterGainDb (-40.0f);   // the base lane must override this static value
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    const auto rendered = renderProject (engine, kRate, kBlock, 1.0, false);

    // Halfway through: base is -6 dB and Trim adds +3 dB. Allow for the
    // master fader's short de-clicking ramp following the continuous curve.
    const float expected = kCentre * juce::Decibels::decibelsToGain (-3.0f);
    CHECK (rendered.getSample (0, (int) (0.5 * kRate))
           == Approx (expected).margin (0.035f));
}

TEST_CASE ("A muted/solo-gated track (audible=false) is silent")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (5.0, 1.0f), 0.0f, 0.0, 0.0, 0, /*audible*/ false));
    engine.play();

    // Render past the gain ramp-down, then confirm silence.
    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 40; ++b) engine.process (buf);
    float m = 0.0f;
    for (int i = 0; i < kBlock; ++i) m = std::max (m, std::abs (buf.getSample (0, i)));
    CHECK (m == Approx (0.0f).margin (1e-4f));
}

TEST_CASE ("PDC delays a track's output by exactly N samples")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    const int delay = 256;
    engine.setState (oneClip (makeDc (5.0, 1.0f), 0.0f, 0.0, 0.0, delay));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    engine.process (buf);   // first block

    // The compensation ring starts silent, so the first `delay` samples are
    // zero and the signal appears exactly after them.
    CHECK (std::abs (buf.getSample (0, delay - 8)) < 0.01f);       // before: silent
    CHECK (buf.getSample (0, delay + 8) == Approx (kCentre).margin (0.01f)); // after
}

TEST_CASE ("Track timing delay moves both pre- and post-fader sends")
{
    auto renderReturn = [] (bool preFader)
    {
        auto state = oneClip (makeDc (5.0, 1.0f));
        state->tracks[0].pdcDelaySamples = 256;

        TrackVoice ret;
        ret.audible = true;
        ret.outputIndex = -1;
        state->tracks.push_back (std::move (ret));

        SendTap send;
        send.destIndex = 1;
        send.levelDb = 0.0f;
        send.preFader = preFader;
        state->tracks[0].sends.push_back (std::move (send));
        state->renderOrder = { 0, 1 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setExportTrackTap (1);   // isolate the exact return from the source's main path
        engine.setState (std::move (state));
        engine.play();

        juce::AudioBuffer<float> block (2, kBlock);
        engine.process (block);
        return std::pair<float, float> { block.getSample (0, 248),
                                         block.getSample (0, 264) };
    };

    for (bool pre : { true, false })
    {
        const auto [before, after] = renderReturn (pre);
        CHECK (std::abs (before) < 0.01f);
        CHECK (std::abs (after) > 0.2f);
    }
}

TEST_CASE ("Seeking invalidates delayed history without leaking the old position")
{
    auto sample = std::make_shared<LoadedSample>();
    sample->sampleRate = kRate;
    sample->lengthSeconds = 3.0;
    sample->buffer.setSize (1, (int) (3.0 * kRate));
    sample->buffer.clear();
    sample->buffer.applyGain (1.0f);
    for (int i = 0; i < (int) kRate; ++i)
        sample->buffer.setSample (0, i, 1.0f);   // first second loud, later silence

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (sample, 0.0f, 0.0, 0.0, 256));
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 4; ++i)
        engine.process (block);                  // fill the delay ring with loud audio
    engine.seekSeconds (2.0);                    // silent part of the source
    engine.process (block);
    CHECK (block.getMagnitude (0, 0, kBlock) < 1.0e-5f);
}

TEST_CASE ("A MIDI track makes sound through the built-in synth")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto withNote = std::make_unique<EngineState>();
    {
        TrackVoice tv;
        tv.isMidi = true;
        tv.audible = true;
        tv.outputIndex = -1;
        tv.notes.push_back ({ /*start*/ 0.0, /*len*/ 0.5, /*note*/ 69, /*vel*/ 0.8f });
        withNote->tracks.push_back (std::move (tv));
        withNote->renderOrder = { 0 };
    }
    engine.setState (std::move (withNote));
    engine.play();

    CHECK (maxAbs (renderConcat (engine, 12, 0)) > 0.05f);   // a note sounds

    SECTION ("the same track with no notes is silent")
    {
        PlaybackEngine quiet;
        quiet.setMasterGainDb (0.0f);
        quiet.prepare (kRate, kBlock);
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = true; tv.audible = true; tv.outputIndex = -1;
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };
        quiet.setState (std::move (st));
        quiet.play();
        CHECK (maxAbs (renderConcat (quiet, 12, 0)) == Approx (0.0f).margin (1e-5f));
    }
}

TEST_CASE ("Fresh playback and repeated exports start at the authored gain and pan",
           "[render-start-state]")
{
    for (const bool dualPan : { false, true })
    {
        CAPTURE (dualPan);
        auto makeState = [dualPan]
        {
            auto state = oneClip (makeDc (1.0, 0.5f));
            auto& track = state->tracks[0];
            track.gainDb = -6.0f;
            track.pan = 0.6f;
            track.dualPan = dualPan;
            track.panLeft = -0.4f;
            track.panRight = 0.8f;
            return state;
        };
        PlaybackEngine fresh, warm;
        for (auto* engine : { &fresh, &warm })
        {
            engine->setMasterGainDb (0.0f);
            engine->prepare (kRate, kBlock);
            engine->setMasterGainDb (-3.0f);
            engine->setState (makeState());
        }
        // Leave the warm engine's fader/pan ramps at their authored values.
        renderProject (warm, kRate, kBlock, 0.1, false);
        const auto expected = renderProject (warm, kRate, kBlock, 0.1, false);
        const auto actual = renderProject (fresh, kRate, kBlock, 0.1, false);
        float difference = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < actual.getNumSamples(); ++i)
                difference = juce::jmax (difference,
                    std::abs (actual.getSample (ch, i) - expected.getSample (ch, i)));
        CHECK (difference < 1.0e-6f);

        PlaybackEngine live;
        live.setMasterGainDb (0.0f);
        live.prepare (kRate, kBlock);
        live.setMasterGainDb (-3.0f);
        live.setState (makeState());
        live.play();
        juce::AudioBuffer<float> block (2, kBlock);
        live.process (block);
        for (int ch = 0; ch < 2; ++ch)
            CHECK (block.getSample (ch, 0)
                   == Catch::Approx (expected.getSample (ch, 0)).margin (1.0e-6f));

        // An actual fader edit during uninterrupted playback must still glide.
        const float previous = block.getSample (0, kBlock - 1);
        auto edited = makeState();
        edited->tracks[0].gainDb = -24.0f;
        live.setState (std::move (edited));
        live.process (block);
        CHECK (std::abs (block.getSample (0, 0) - previous) < 0.001f);
        CHECK (block.getSample (0, kBlock - 1) < previous);
    }
}

TEST_CASE ("Offline render bounces the mix, normalizes, and round-trips to WAV")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (makeDc (2.0, 1.0f)));   // 2 s DC, centre/unity

    auto mix = renderProject (engine, kRate, kBlock, /*length*/ 1.0, /*normalize*/ false);

    REQUIRE (mix.getNumSamples() == (int) (kRate * 1.0));
    // Mid-render sits at the constant-power centre level.
    CHECK (mix.getSample (0, (int) (kRate * 0.5)) == Approx (kCentre).margin (0.01f));

    SECTION ("normalize lifts the true peak to -1 dBTP")
    {
        engine.prepare (kRate, kBlock);
        engine.setState (oneClip (makeDc (2.0, 0.2f)));   // quiet source
        auto norm = renderProject (engine, kRate, kBlock, 1.0, /*normalize*/ true);
        // DC has no inter-sample overshoot, so the sample peak lands at -1 dBFS.
        const float peak = norm.getMagnitude (0, norm.getNumSamples());
        CHECK (peak == Approx (juce::Decibels::decibelsToGain (-1.0f)).margin (0.01f));
    }

    SECTION ("24-bit WAV write/read preserves the samples")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-export", ".wav");
        REQUIRE (writeWav24 (mix, kRate, file));

        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
        REQUIRE (reader != nullptr);
        CHECK ((int) reader->lengthInSamples == mix.getNumSamples());

        juce::AudioBuffer<float> back (2, (int) reader->lengthInSamples);
        reader->read (&back, 0, (int) reader->lengthInSamples, 0, true, true);
        CHECK (back.getSample (0, (int) (kRate * 0.5)) == Approx (kCentre).margin (0.005f));
        file.deleteFile();
    }
}

TEST_CASE ("Momentary LUFS tracks level (louder reads higher; silence floors)")
{
    auto sineSample = [] (double rate, double seconds, float amp)
    {
        auto s = std::make_shared<LoadedSample>();
        s->sampleRate = rate;
        s->lengthSeconds = seconds;
        s->buffer.setSize (1, (int) (rate * seconds));
        for (int i = 0; i < s->buffer.getNumSamples(); ++i)
            s->buffer.setSample (0, i,
                amp * std::sin ((float) i * 2.0f * 3.14159265f * 1000.0f / (float) rate));
        return s;
    };

    auto measure = [&] (float amp)
    {
        PlaybackEngine e;
        e.setMasterGainDb (0.0f);
        e.prepare (kRate, kBlock);
        e.setState (oneClip (sineSample (kRate, 2.0, amp)));
        renderProject (e, kRate, kBlock, 1.0, false);   // runs the meter's EMA
        return e.getMomentaryLufs();
    };

    const float loud  = measure (0.8f);
    const float quiet = measure (0.1f);
    CHECK (loud > quiet + 10.0f);   // a louder mix reads a higher LUFS
    CHECK (loud > -20.0f);          // a hot signal is nowhere near the floor

    SECTION ("silence sits at the floor")
    {
        PlaybackEngine e;
        e.setMasterGainDb (0.0f);
        e.prepare (kRate, kBlock);
        e.setState (std::make_unique<EngineState>());   // nothing to play
        renderProject (e, kRate, kBlock, 1.0, false);
        CHECK (e.getMomentaryLufs() <= -60.0f);
    }
}

TEST_CASE ("A full loudness reset clears every reading after an offline render")
{
    // After an agent's analysis render ran through the meters, the momentary
    // and short-term readings (decaying averages) kept showing it and fed the
    // integrated reading; a program reset alone left them.
    auto tone = std::make_shared<LoadedSample>();
    tone->sampleRate = kRate;
    tone->lengthSeconds = 4.0;
    tone->buffer.setSize (1, (int) (kRate * 4.0));
    for (int i = 0; i < tone->buffer.getNumSamples(); ++i)
        tone->buffer.setSample (0, i, 0.5f * std::sin ((float) i * 2.0f * 3.14159265f * 1000.0f / (float) kRate));

    PlaybackEngine e;
    e.setMasterGainDb (0.0f);
    e.prepare (kRate, kBlock);
    e.setState (oneClip (tone));
    renderProject (e, kRate, kBlock, 3.5, false);
    REQUIRE (e.getMomentaryLufs() > -30.0f);
    REQUIRE (e.getShortTermLufs() > -30.0f);
    REQUIRE (e.getIntegratedLufs() > -30.0f);

    e.resetAllLoudness();
    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 8; ++i)
        e.process (block);   // live and stopped: silence
    CHECK (e.getMomentaryLufs() <= -69.0f);
    CHECK (e.getShortTermLufs() <= -69.0f);
    CHECK (e.getIntegratedLufs() <= -69.0f);
}

TEST_CASE ("Short-term, gated integrated LUFS and loudness range track a program")
{
    auto programSample = [] (double seconds, float quietAmp, float loudAmp)
    {
        auto sample = std::make_shared<LoadedSample>();
        sample->sampleRate = kRate;
        sample->lengthSeconds = seconds;
        sample->buffer.setSize (1, (int) (kRate * seconds));
        const int changeAt = sample->buffer.getNumSamples() / 2;
        for (int i = 0; i < sample->buffer.getNumSamples(); ++i)
        {
            const float amp = i < changeAt ? quietAmp : loudAmp;
            sample->buffer.setSample (0, i,
                amp * std::sin ((float) i * 2.0f * 3.14159265f * 1000.0f / (float) kRate));
        }
        return sample;
    };

    SECTION ("a steady program converges across all time scales")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (oneClip (programSample (8.0, 0.2f, 0.2f)));
        renderProject (engine, kRate, kBlock, 8.0, false);

        CHECK (engine.getShortTermLufs() > -40.0f);
        CHECK (engine.getIntegratedLufs() > -40.0f);
        CHECK (std::abs (engine.getShortTermLufs() - engine.getIntegratedLufs()) < 3.0f);
        CHECK (engine.getLoudnessRange() < 3.0f);
    }

    SECTION ("a quiet-to-loud program reports useful range")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (oneClip (programSample (10.0, 0.04f, 0.4f)));
        renderProject (engine, kRate, kBlock, 10.0, false);

        const float dynamicIntegrated = engine.getIntegratedLufs();
        PlaybackEngine loudReference;
        loudReference.setMasterGainDb (0.0f);
        loudReference.prepare (kRate, kBlock);
        loudReference.setState (oneClip (programSample (10.0, 0.4f, 0.4f)));
        renderProject (loudReference, kRate, kBlock, 10.0, false);

        // The first half is 20 dB quieter and falls below the relative gate,
        // so integrated loudness stays close to an all-loud reference.
        CHECK (std::abs (dynamicIntegrated - loudReference.getIntegratedLufs()) < 2.0f);
        CHECK (engine.getLoudnessRange() > 4.0f);

        engine.setState (std::make_unique<EngineState>());
        engine.resetProgramLoudness();
        juce::AudioBuffer<float> silence (2, kBlock);
        silence.clear();
        engine.process (silence);
        CHECK (engine.getIntegratedLufs() <= -69.0f);
        CHECK (engine.getLoudnessRange() == Approx (0.0f));
    }
}

TEST_CASE ("Stereo VU metering is calibrated and follows 300 ms ballistics")
{
    auto stereoSine = [] (double seconds, float leftPeak, float rightPeak)
    {
        auto sample = std::make_shared<LoadedSample>();
        sample->sampleRate = kRate;
        sample->lengthSeconds = seconds;
        sample->buffer.setSize (2, (int) (kRate * seconds));
        for (int i = 0; i < sample->buffer.getNumSamples(); ++i)
        {
            const float wave = std::sin ((float) i * 2.0f * 3.14159265f
                                         * 1000.0f / (float) kRate);
            sample->buffer.setSample (0, i, leftPeak * wave);
            sample->buffer.setSample (1, i, rightPeak * wave);
        }
        return sample;
    };
    const auto vu = [] (float level)
    {
        return juce::Decibels::gainToDecibels (level, -80.0f)
               - PlaybackEngine::masterVuReferenceDbfs;
    };
    const float referencePeak = juce::Decibels::decibelsToGain (
        PlaybackEngine::masterVuReferenceDbfs) * std::sqrt (2.0f);

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.setPanLaw (dsp::PanLaw::zeroDb);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (stereoSine (2.0, referencePeak, 0.0f)));

    renderProject (engine, kRate, kBlock, 0.1, false);
    CHECK (vu (engine.getMasterVuL()) < -2.0f);
    CHECK (vu (engine.getMasterVuL()) > -6.0f);

    // Another 200 ms lands exactly on the nominal 300 ms settling point.
    renderProject (engine, kRate, kBlock, 0.2, false);
    CHECK (vu (engine.getMasterVuL()) == Approx (0.0f).margin (0.25f));
    CHECK (engine.getMasterVuR() < 1.0e-5f);
}

TEST_CASE ("Seeking moves the playhead; a clip stays put on the timeline")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    // A clip that lives from 1.0 s to 1.5 s only.
    auto st = std::make_unique<EngineState>();
    TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
    ClipVoice cv; cv.sample = makeDc (0.5, 1.0f);
    cv.startSeconds = 1.0; cv.lengthSeconds = 0.5; cv.gain = 1.0f;
    tv.clips.push_back (std::move (cv));
    st->tracks.push_back (std::move (tv));
    st->renderOrder = { 0 };
    engine.setState (std::move (st));

    engine.seekSeconds (1.1);   // inside the clip
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    engine.process (buf);
    CHECK (buf.getSample (0, 50) == Approx (kCentre).margin (0.02f));   // audible
    CHECK (engine.getPlayheadSeconds() > 1.1);

    engine.seekSeconds (3.0);   // past the clip → silence
    engine.process (buf);
    float m = 0.0f;
    for (int i = 0; i < kBlock; ++i) m = std::max (m, std::abs (buf.getSample (0, i)));
    CHECK (m == Approx (0.0f).margin (1e-4f));
}

TEST_CASE ("Plugin playhead follows tempo-map position and current BPM")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    state->tempoMap = music::TempoMap ({ { 0.0, 120.0, false },
                                          { 4.0,  60.0, false } });
    state->timeSignatureMap = music::TimeSignatureMap (
        { { 0.0, { 4, 4 } }, { 8.0, { 3, 4 } } });
    engine.setState (std::move (state));
    engine.seekSeconds (3.0); // 4 quarters at 120 = 2 s, then one at 60 = 1 s
    engine.play();

    juce::AudioBuffer<float> buffer (2, kBlock);
    engine.process (buffer);
    const auto pos = engine.pluginPlayHead()->getPosition();
    REQUIRE (pos.hasValue());
    REQUIRE (pos->getBpm().hasValue());
    REQUIRE (pos->getPpqPosition().hasValue());
    CHECK (*pos->getBpm() == Approx (60.0));
    CHECK (*pos->getPpqPosition() == Approx (5.0));

    engine.seekSeconds (6.0); // quarter 8, where the meter becomes 3/4
    engine.process (buffer);
    const auto changed = engine.pluginPlayHead()->getPosition();
    REQUIRE (changed.hasValue());
    REQUIRE (changed->getTimeSignature().hasValue());
    CHECK (changed->getTimeSignature()->numerator == 3);
    CHECK (changed->getTimeSignature()->denominator == 4);
}

TEST_CASE ("True-peak catches inter-sample overshoot a sample meter misses")
{
    // A Fs/4 sine phase-shifted 45 deg: samples land at +/-0.707*a (in pairs),
    // but the real waveform peaks at a BETWEEN samples (~+3 dB above sample peak).
    const float a = 0.5f;
    const int   n = 4000;
    juce::AudioBuffer<float> buf (1, n);
    for (int i = 0; i < n; ++i)
        buf.setSample (0, i, a * (float) std::sin (juce::MathConstants<double>::halfPi * i
                                                   + juce::MathConstants<double>::pi / 4.0));

    const float samplePeak = buf.getMagnitude (0, n);
    const double samplePeakDb = juce::Decibels::gainToDecibels (samplePeak);
    const double tpDb = dishsoap::truePeakDb (buf);

    CHECK (tpDb > samplePeakDb + 2.0);            // overshoot detected (~3 dB)
    CHECK (tpDb == Catch::Approx (juce::Decibels::gainToDecibels (a)).margin (0.6));
}

TEST_CASE ("16-bit dithered WAV round-trips within a quantisation step")
{
    const double sr = 48000.0;
    const int    n  = 2000;
    juce::AudioBuffer<float> buf (1, n);
    for (int i = 0; i < n; ++i)
        buf.setSample (0, i, 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr));

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-dither", ".wav");
    REQUIRE (dishsoap::writeWav (buf, sr, file, 16));

    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    REQUIRE (reader != nullptr);
    CHECK (reader->bitsPerSample == 16);

    juce::AudioBuffer<float> back (1, (int) reader->lengthInSamples);
    reader->read (&back, 0, (int) reader->lengthInSamples, 0, true, false);
    // Dither + 16-bit quantisation keeps every sample within a couple of LSBs.
    for (int i = 100; i < n - 100; ++i)
        CHECK (std::abs (back.getSample (0, i) - buf.getSample (0, i)) < 4.0f / 32768.0f);
    file.deleteFile();
}

TEST_CASE ("Delivery metadata is embedded in WAV, Ogg, and FLAC exports")
{
    juce::AudioBuffer<float> audio (1, 1024);
    audio.clear();
    const DeliveryMetadata metadata { "Night Drive", "Dish Soap", "USABC2600001" };
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const auto wav = temp.getNonexistentChildFile ("dishsoap-metadata", ".wav");
    const auto ogg = temp.getNonexistentChildFile ("dishsoap-metadata", ".ogg");
    const auto flac = temp.getNonexistentChildFile ("dishsoap-metadata", ".flac");

    REQUIRE (writeWav (audio, 48000.0, wav, 24, 0, metadata));
    REQUIRE (writeOgg (audio, 48000.0, ogg, 6, metadata));
    REQUIRE (writeFlac (audio, 48000.0, flac, 24, metadata));

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> wavReader (formats.createReaderFor (wav));
    REQUIRE (wavReader != nullptr);
    CHECK (wavReader->metadataValues[juce::WavAudioFormat::riffInfoTitle] == "Night Drive");
    CHECK (wavReader->metadataValues[juce::WavAudioFormat::riffInfoArtist] == "Dish Soap");
    CHECK (wavReader->metadataValues[
        juce::WavAudioFormat::internationalStandardRecordingCode] == "USABC2600001");

    std::unique_ptr<juce::AudioFormatReader> oggReader (formats.createReaderFor (ogg));
    REQUIRE (oggReader != nullptr);
    CHECK (oggReader->metadataValues[juce::OggVorbisAudioFormat::id3title] == "Night Drive");
    CHECK (oggReader->metadataValues[juce::OggVorbisAudioFormat::id3artist] == "Dish Soap");
    CHECK (oggReader->metadataValues[juce::OggVorbisAudioFormat::id3comment]
           == "ISRC=USABC2600001");

    // JUCE reads FLAC audio but not its Vorbis comments, so verify both the
    // post-tag file's decodability and the standard comment payload bytes.
    std::unique_ptr<juce::AudioFormatReader> flacReader (formats.createReaderFor (flac));
    REQUIRE (flacReader != nullptr);
    juce::MemoryBlock flacBytes;
    REQUIRE (flac.loadFileAsData (flacBytes));
    const auto* begin = static_cast<const char*> (flacBytes.getData());
    const auto* end = begin + flacBytes.getSize();
    auto contains = [begin, end] (const std::string& needle)
    {
        return std::search (begin, end, needle.begin(), needle.end()) != end;
    };
    CHECK (contains ("TITLE=Night Drive"));
    CHECK (contains ("ARTIST=Dish Soap"));
    CHECK (contains ("ISRC=USABC2600001"));

    wav.deleteFile();
    ogg.deleteFile();
    flac.deleteFile();
}

TEST_CASE ("Failed and cancelled exports preserve an existing destination", "[export-safety]")
{
    juce::TemporaryFile fixture (".wav");
    const auto file = fixture.getFile();
    const juce::String original ("existing approved master");
    REQUIRE (file.replaceWithText (original));

    SECTION ("Cancelling a partially written hardware or MIDI export")
    {
        {
            ExportFileTransaction transaction (file);
            auto stream = transaction.createStream();
            REQUIRE (stream != nullptr);
            REQUIRE (stream->writeText ("incomplete replacement", false, false, nullptr));
            // Destruction without commit models cancellation or capture overflow.
        }
        CHECK (file.loadFileAsString() == original);
    }

    SECTION ("Encoder creation and partial encoding failures")
    {
        struct FailingFormat final : juce::WavAudioFormat
        {
            bool rejectCreation = false;
            struct Writer final : juce::AudioFormatWriter
            {
                explicit Writer (juce::OutputStream* outputToUse)
                    : AudioFormatWriter (outputToUse, "Failing", 48000.0, 1, 24) {}
                bool write (const int**, int) override
                {
                    output->writeText ("partial encoded audio", false, false, nullptr);
                    return false;
                }
            };
            std::unique_ptr<juce::AudioFormatWriter> createWriterFor (
                std::unique_ptr<juce::OutputStream>& stream,
                const juce::AudioFormatWriterOptions&) override
            {
                if (rejectCreation) return {};
                return std::make_unique<Writer> (stream.release());
            }
        } format;

        juce::AudioBuffer<float> audio (1, 512);
        audio.clear();
        for (const bool reject : { false, true })
            for (const int bits : { 16, 24 })
            {
                format.rejectCreation = reject;
                CHECK_FALSE (writeWith (format, audio, 48000.0, file, bits));
                CHECK (file.loadFileAsString() == original);
            }
    }

    SECTION ("Successful replacement is finalized and decodable")
    {
        juce::AudioBuffer<float> audio (1, 512);
        audio.clear();
        audio.setSample (0, 32, 0.5f);
        REQUIRE (writeWav (audio, 48000.0, file, 24));
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 512);
        CHECK (reader->sampleRate == 48000.0);
    }
}

TEST_CASE ("Companion exports cannot replace their main delivery", "[export-safety]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory);
    for (const auto extension : { ".wav", ".flac", ".FLAC", ".ogg", ".OGG" })
    {
        const auto master = folder.getChildFile (juce::String ("approved") + extension);
        for (int format = 1; format <= 3; ++format)
        {
            const auto copy = companionFileFor (master, format);
            CHECK_FALSE (copy.getFullPathName().equalsIgnoreCase (master.getFullPathName()));
            CHECK (copy.getParentDirectory() == master.getParentDirectory());
        }
    }
}

TEST_CASE ("A playing session (launcher) clip mutes only that track's arrangement")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    // Two audio tracks panned hard L / hard R, so the L channel isolates track 0
    // and the R channel isolates track 1. Each plays a distinct DC on its timeline.
    auto mkTrack = [] (float pan, float dc)
    {
        TrackVoice tv;
        tv.isMidi = false; tv.audible = true; tv.gainDb = 0.0f; tv.pan = pan; tv.outputIndex = -1;
        ClipVoice cv;
        cv.sample = makeDc (10.0, dc);
        cv.startSeconds = 0.0; cv.lengthSeconds = 10.0; cv.offsetSeconds = 0.0; cv.gain = 1.0f;
        tv.clips.push_back (std::move (cv));
        return tv;
    };
    auto st = std::make_unique<EngineState>();
    st->tracks.push_back (mkTrack (-1.0f, 1.0f));   // track 0 timeline -> L, level 1.0
    st->tracks.push_back (mkTrack ( 1.0f, 1.0f));   // track 1 timeline -> R, level 1.0
    st->renderOrder = { 0, 1 };
    engine.setState (std::move (st));

    // Track 0 has a launcher AUDIO slot at a clearly different level (0.4).
    auto ls = std::make_unique<LauncherState>();
    ls->tracks.resize (2);
    LauncherSlotVoice slot;
    slot.sample = makeDc (10.0, 0.4f);
    slot.loopSeconds = 10.0; slot.offsetSeconds = 0.0; slot.gain = 1.0f; slot.scene = 0;
    ls->tracks[0].push_back (slot);
    engine.setLauncherState (std::move (ls));

    engine.setLaunchQuantum (2);   // instant — no wait for a bar boundary
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    auto renderN = [&] (int n) { for (int b = 0; b < n; ++b) engine.process (buf); };

    // Before launching: both tracks play their timeline (arrangement).
    renderN (40);
    CHECK (buf.getSample (0, 100) == Approx (1.0f).margin (0.03f));   // track 0 arrangement
    CHECK (buf.getSample (1, 100) == Approx (1.0f).margin (0.03f));   // track 1 arrangement

    // Launch track 0's session clip: track 0 switches to the launcher level (0.4),
    // track 1's arrangement is untouched (per-track override).
    engine.launchSlot (0, 0);
    renderN (40);
    CHECK (buf.getSample (0, 100) == Approx (0.4f).margin (0.05f));   // session owns track 0
    CHECK (buf.getSample (1, 100) == Approx (1.0f).margin (0.03f));   // track 1 unaffected

    // Back to Arrangement: track 0 returns to its timeline clip.
    engine.stopAllLauncher();
    renderN (40);
    CHECK (buf.getSample (0, 100) == Approx (1.0f).margin (0.03f));   // arrangement restored
    CHECK (buf.getSample (1, 100) == Approx (1.0f).margin (0.03f));
}

TEST_CASE ("Launcher MIDI honours the project Fill condition", "[engine][launcher][midi]")
{
    auto renderFill = [] (bool fillActive)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);

        auto state = std::make_unique<EngineState>();
        state->fillMode = fillActive;
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.outputIndex = -1;
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        engine.setState (std::move (state));

        auto launcher = std::make_unique<LauncherState>();
        launcher->tracks.resize (1);
        LauncherSlotVoice slot;
        slot.scene = 0;
        slot.loopSeconds = 0.25;
        NoteEvent note;
        note.startSeconds = 0.0;
        note.lengthSeconds = 0.1;
        note.note = 69;
        note.velocity = 0.8f;
        note.condition = music::NoteCondition::fill;
        slot.notes.push_back (note);
        launcher->tracks[0].push_back (std::move (slot));
        engine.setLauncherState (std::move (launcher));
        engine.setLaunchQuantum (2);
        engine.launchSlot (0, 0);
        engine.play();
        return maxAbs (renderConcat (engine, 12, 0));
    };

    CHECK (renderFill (false) == Approx (0.0f).margin (1.0e-5f));
    CHECK (renderFill (true) > 0.05f);
}

TEST_CASE ("Launcher MIDI gates ratchets once and scopes Previous per content pass",
           "[engine][launcher][midi][conditions]")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto capture = std::make_shared<MidiCaptureProcessor> (true);
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    PluginSlot instrument;
    instrument.instance = capture;
    instrument.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrument));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));

    auto launcher = std::make_unique<LauncherState>();
    launcher->tracks.resize (1);
    LauncherSlotVoice slot;
    slot.scene = 0;
    slot.loopSeconds = 0.5;
    slot.conditionPassesPerLoop = 2;

    for (int ratchet = 0; ratchet < 3; ++ratchet)
    {
        NoteEvent note;
        note.startSeconds = ratchet * 0.02;
        note.lengthSeconds = 0.01;
        note.note = 60;
        note.condition = music::NoteCondition::notPrevious;
        note.conditionGroup = 7;   // one authored note, three retriggers
        note.conditionPassOffset = 0;
        slot.notes.push_back (note);
    }

    NoteEvent nextPass;
    nextPass.startSeconds = 0.25;
    nextPass.lengthSeconds = 0.05;
    nextPass.note = 64;
    nextPass.condition = music::NoteCondition::notPrevious;
    nextPass.conditionGroup = 8;
    nextPass.conditionPassOffset = 1;
    slot.notes.push_back (nextPass);

    launcher->tracks[0].push_back (std::move (slot));
    engine.setLauncherState (std::move (launcher));
    engine.setLaunchQuantum (2);
    engine.launchSlot (0, 0);
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 30; ++i)
        engine.process (block);

    CHECK (capture->noteOnCount == 4);
    CHECK (capture->lastNote == 64);
}

TEST_CASE ("Launcher MIDI sends source-level controller events to instruments",
           "[engine][launcher][midi][cc]")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto capture = std::make_shared<MidiCaptureProcessor> (true);
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    PluginSlot instrument;
    instrument.instance = capture;
    instrument.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrument));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));

    auto launcher = std::make_unique<LauncherState>();
    launcher->tracks.resize (1);
    LauncherSlotVoice slot;
    slot.scene = 0;
    slot.loopSeconds = 1.0;
    slot.ccEvents.push_back ({ 0.0, juce::MidiMessage::controllerEvent (1, 74, 99) });
    slot.ccEvents.push_back ({ 0.0, juce::MidiMessage::aftertouchChange (1, 60, 80) });
    launcher->tracks[0].push_back (std::move (slot));
    engine.setLauncherState (std::move (launcher));
    engine.setLaunchQuantum (2);
    engine.launchSlot (0, 0);
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    CHECK (capture->sawController);
    CHECK (capture->lastControllerValue == 99);
    CHECK (capture->sawPolyPressure);
    CHECK (capture->lastPressureNote == 60);
}

TEST_CASE ("Launcher follow actions switch and stop at exact loop boundaries",
           "[engine][launcher][follow]")
{
    constexpr int blockSize = 128;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, blockSize);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = false;
    track.audible = true;
    track.outputIndex = -1;
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));

    auto launcher = std::make_unique<LauncherState>();
    launcher->tracks.resize (1);
    LauncherSlotVoice first;
    first.scene = 2;
    first.sample = makeDc (1.0, 0.25f);
    first.loopSeconds = 64.0 / kRate;
    first.followAction = LauncherFollowAction::next;
    first.followLoops = 2;
    launcher->tracks[0].push_back (first);

    LauncherSlotVoice second;
    second.scene = 5;
    second.sample = makeDc (1.0, 0.5f);
    second.loopSeconds = 64.0 / kRate;
    second.followAction = LauncherFollowAction::stop;
    second.followLoops = 1;
    launcher->tracks[0].push_back (second);
    engine.setLauncherState (std::move (launcher));

    engine.setLaunchQuantum (2);
    engine.launchSlot (0, 2);
    engine.play();
    juce::AudioBuffer<float> block (2, blockSize);
    engine.process (block);
    CHECK (engine.getLauncherPlaying (0) == 5);

    juce::AudioBuffer<float> halfBlock (2, 64);
    engine.process (halfBlock);
    CHECK (engine.getLauncherPlaying (0) == PlaybackEngine::kLNone);
}

TEST_CASE ("Launcher follow chance and random choice are deterministic",
           "[engine][launcher][follow]")
{
    auto run = [] (float chance)
    {
        PlaybackEngine engine;
        engine.prepare (kRate, 64);
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = false;
        track.audible = true;
        track.outputIndex = -1;
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        engine.setState (std::move (state));

        auto launcher = std::make_unique<LauncherState>();
        launcher->tracks.resize (1);
        for (const int scene : { 1, 4, 9 })
        {
            LauncherSlotVoice slot;
            slot.scene = scene;
            slot.sample = makeDc (1.0, 0.2f);
            slot.loopSeconds = 64.0 / kRate;
            if (scene == 1)
            {
                slot.followAction = LauncherFollowAction::random;
                slot.followChance = chance;
            }
            launcher->tracks[0].push_back (std::move (slot));
        }
        engine.setLauncherState (std::move (launcher));
        engine.setLaunchQuantum (2);
        engine.launchSlot (0, 1);
        engine.play();
        juce::AudioBuffer<float> block (2, 64);
        engine.process (block);
        return engine.getLauncherPlaying (0);
    };

    CHECK (run (0.0f) == 1);
    const int firstChoice = run (1.0f);
    CHECK ((firstChoice == 4 || firstChoice == 9));
    CHECK (run (1.0f) == firstChoice);
}

namespace
{
    // Frequency of a strong periodic signal from its zero-crossing rate over the
    // steady-state middle third.
    double synthFreq (const std::vector<float>& v, double sr)
    {
        const int n = (int) v.size(), a = n / 3, b = 2 * n / 3;
        int cross = 0;
        for (int i = a + 1; i < b; ++i)
            if ((v[(size_t) i - 1] <= 0.0f) != (v[(size_t) i] <= 0.0f)) ++cross;
        return (cross / 2.0) / ((double) (b - a - 1) / sr);
    }

    std::vector<float> renderSynth (SimpleSynth& s, int blocks, int block)
    {
        juce::AudioBuffer<float> buf (1, block);
        std::vector<float> out;
        for (int b = 0; b < blocks; ++b)
        {
            buf.clear();
            s.render (buf, block);
            for (int i = 0; i < block; ++i) out.push_back (buf.getSample (0, i));
        }
        return out;
    }
}

TEST_CASE ("Built-in synth responds to pitch-bend and sustain")
{
    const double sr = 48000.0;
    const int    block = 512;

    SECTION ("pitch-bend shifts the voice frequency")
    {
        SimpleSynth s;
        s.prepare (sr, block);
        s.noteOn (69, 1.0f, -1, 0);                 // A4 held (440 Hz)
        CHECK (synthFreq (renderSynth (s, 8, block), sr) == Approx (440.0).margin (15.0));

        s.handleController (juce::MidiMessage::pitchWheel (1, 16383));   // +full = +2 semis
        renderSynth (s, 8, block);                  // let the smoother settle
        CHECK (synthFreq (renderSynth (s, 8, block), sr) == Approx (493.9).margin (22.0));
    }

    SECTION ("the sustain pedal holds a note past its length")
    {
        SimpleSynth s;
        s.prepare (sr, block);
        s.handleController (juce::MidiMessage::controllerEvent (1, 64, 127));   // pedal down
        s.noteOn (60, 1.0f, block, 0);              // one-block length, then would release

        auto held = renderSynth (s, 24, block);     // long after the note's length
        double e = 0.0;
        for (int i = (int) held.size() - block; i < (int) held.size(); ++i) e += held[(size_t) i] * held[(size_t) i];
        CHECK (std::sqrt (e / block) > 0.001);      // still ringing - the pedal held it
    }
}

TEST_CASE ("A looping clip repeats its content instead of going silent")
{
    // A 0.5 s source under a 2.0 s clip. Without looping the last 1.5 s is
    // silence; with loopSeconds = 0.5 the source repeats four times.
    auto makeLooped = [] (double loopSeconds)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
        ClipVoice cv;
        cv.sample        = makeDc (0.5, 1.0f);
        cv.startSeconds  = 0.0;
        cv.lengthSeconds = 2.0;
        cv.gain          = 1.0f;
        cv.loopSeconds   = loopSeconds;
        tv.clips.push_back (std::move (cv));
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };
        return st;
    };

    // Peak level of one block rendered from `atSeconds`.
    auto peakAt = [] (PlaybackEngine& e, double atSeconds)
    {
        juce::AudioBuffer<float> buf (2, kBlock);
        e.seekSeconds (atSeconds);
        e.play();
        e.process (buf);
        float m = 0.0f;
        for (int i = 0; i < kBlock; ++i) m = std::max (m, std::abs (buf.getSample (0, i)));
        return m;
    };

    SECTION ("without looping, past the source is silence")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (makeLooped (0.0));

        CHECK (peakAt (engine, 0.1) == Approx (kCentre).margin (0.02f));   // inside the source
        CHECK (peakAt (engine, 1.2) == Approx (0.0f).margin (1e-4f));      // past it
    }

    SECTION ("with looping, later repetitions are audible")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (makeLooped (0.5));

        CHECK (peakAt (engine, 0.1) == Approx (kCentre).margin (0.02f));   // 1st repetition
        CHECK (peakAt (engine, 0.6) == Approx (kCentre).margin (0.02f));   // 2nd
        CHECK (peakAt (engine, 1.2) == Approx (kCentre).margin (0.02f));   // 3rd
        CHECK (peakAt (engine, 1.7) == Approx (kCentre).margin (0.02f));   // 4th
        CHECK (peakAt (engine, 2.5) == Approx (0.0f).margin (1e-4f));      // past the CLIP: silent
    }
}

TEST_CASE ("Input stage: trim scales and polarity inverts before the fader")
{
    // Two tracks playing the SAME constant signal into the master. Flipping the
    // polarity of one must cancel the sum - that is the actual reason the
    // control exists (fixing a mis-wired mic pair), and it is the only way to
    // prove the sign really changed rather than just the level.
    auto twoTracks = [] (bool invertSecond, float trimDbSecond)
    {
        auto st = std::make_unique<EngineState>();
        for (int i = 0; i < 2; ++i)
        {
            TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
            ClipVoice cv;
            cv.sample        = makeDc (5.0, 1.0f);
            cv.startSeconds  = 0.0;
            cv.lengthSeconds = 5.0;
            cv.gain          = 1.0f;
            tv.clips.push_back (std::move (cv));
            if (i == 1)
            {
                tv.invertPol = invertSecond;
                tv.trimDb    = trimDbSecond;
            }
            st->tracks.push_back (std::move (tv));
        }
        st->renderOrder = { 0, 1 };
        return st;
    };

    auto peak = [] (std::unique_ptr<EngineState> st)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();
        juce::AudioBuffer<float> buf (2, kBlock);
        engine.process (buf);
        float m = 0.0f;
        for (int i = 0; i < kBlock; ++i) m = std::max (m, std::abs (buf.getSample (0, i)));
        return m;
    };

    const float both = peak (twoTracks (false, 0.0f));
    CHECK (both > 0.5f);                                    // they sum

    SECTION ("polarity invert cancels an identical signal")
    {
        CHECK (peak (twoTracks (true, 0.0f)) == Approx (0.0f).margin (1e-4f));
    }

    SECTION ("trim changes level without changing sign")
    {
        // -6 dB on one of two identical tracks: the sum drops but stays positive.
        const float trimmed = peak (twoTracks (false, -6.0f));
        CHECK (trimmed < both);
        CHECK (trimmed > 0.4f * both);
    }

    SECTION ("trim and polarity compose: -6 dB inverted does not fully cancel")
    {
        const float mixed = peak (twoTracks (true, -6.0f));
        CHECK (mixed > 1e-3f);          // partial cancellation only
        CHECK (mixed < both);
    }
}

TEST_CASE ("Clip latch catches an overload and stays lit until cleared")
{
    // The point of a LATCH: the UI samples meters ~30x a second, so a brief
    // overload can happen entirely between two frames. A peak reading would
    // miss it; the flag must survive until someone clears it.
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto st = std::make_unique<EngineState>();
    TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
    ClipVoice cv;
    cv.sample        = makeDc (5.0, 1.0f);
    cv.startSeconds  = 0.0;
    cv.lengthSeconds = 5.0;
    cv.gain          = 1.0f;
    tv.trimDb = 12.0f;              // drive it well past full scale
    tv.clips.push_back (std::move (cv));
    st->tracks.push_back (std::move (tv));
    st->renderOrder = { 0 };
    engine.setState (std::move (st));

    CHECK_FALSE (engine.getTrackClipped (0));   // nothing has played yet

    engine.seekSeconds (0.5);
    engine.play();
    juce::AudioBuffer<float> buf (2, kBlock);
    engine.process (buf);
    CHECK (engine.getTrackClipped (0));
    CHECK (engine.getMasterClipped());

    // Silence afterwards must NOT put the light out by itself.
    engine.stop();
    engine.seekSeconds (100.0);
    engine.process (buf);
    CHECK (engine.getTrackClipped (0));

    engine.clearTrackClipped (0);
    engine.clearMasterClipped();
    CHECK_FALSE (engine.getTrackClipped (0));
    CHECK_FALSE (engine.getMasterClipped());
}

TEST_CASE ("Input high-pass cuts lows and passes highs")
{
    // A sine at a known frequency through one track, measured after the input
    // stage. Level alone would not prove a HIGH-pass - it has to pass a high
    // tone at (near) full level while cutting a low one, so both are measured
    // with the same filter setting.
    auto makeSine = [] (double seconds, double freq)
    {
        auto s = std::make_shared<LoadedSample>();
        const int n = (int) (seconds * kRate);
        s->sampleRate = kRate;
        s->buffer.setSize (1, n);
        for (int i = 0; i < n; ++i)
            s->buffer.setSample (0, i,
                (float) std::sin (2.0 * 3.14159265358979 * freq * (double) i / kRate));
        return s;
    };

    auto peakAt = [&] (double freq, float hpHz)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
        tv.hpHz = hpHz;
        ClipVoice cv;
        cv.sample        = makeSine (5.0, freq);
        cv.startSeconds  = 0.0;
        cv.lengthSeconds = 5.0;
        cv.gain          = 1.0f;
        tv.clips.push_back (std::move (cv));
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();

        // Render a few blocks so the filter is past its own settling, then
        // measure the last one.
        juce::AudioBuffer<float> buf (2, kBlock);
        float m = 0.0f;
        for (int b = 0; b < 8; ++b)
        {
            engine.process (buf);
            if (b == 7)
                for (int i = 0; i < kBlock; ++i)
                    m = std::max (m, std::abs (buf.getSample (0, i)));
        }
        return m;
    };

    SECTION ("off by default: a low tone comes through untouched")
    {
        const float openLow = peakAt (40.0, 0.0f);
        CHECK (openLow > 0.5f);
    }

    SECTION ("a 120 Hz filter cuts 40 Hz hard and leaves 1 kHz alone")
    {
        const float lowOpen  = peakAt (40.0,   0.0f);
        const float lowFilt  = peakAt (40.0, 120.0f);
        const float highOpen = peakAt (1000.0,   0.0f);
        const float highFilt = peakAt (1000.0, 120.0f);

        // Two octaves below a 12 dB/oct cutoff is about -24 dB, so well under
        // a quarter of the unfiltered level. Being generous here keeps the test
        // about "does it filter" rather than pinning an exact response.
        CHECK (lowFilt < lowOpen * 0.25f);
        // The passband must be essentially untouched, or the filter is eating
        // the signal it was supposed to protect.
        CHECK (highFilt > highOpen * 0.9f);
    }
}

TEST_CASE ("Pre-fader metering reads the level before the fader")
{
    // One track of DC 1.0 with its fader pulled to -20 dB. The post-fader
    // meter must follow the fader down; the pre-fader meter must not move.
    auto run = [] (bool preFader)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
        tv.gainDb = -20.0f;
        ClipVoice cv;
        cv.sample        = makeDc (5.0, 1.0f);
        cv.startSeconds  = 0.0;
        cv.lengthSeconds = 5.0;
        cv.gain          = 1.0f;
        tv.clips.push_back (std::move (cv));
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.setPreFaderMetering (preFader);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();

        // A few blocks so the gain smoother settles at -20 dB.
        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 8; ++b) engine.process (buf);
        return engine.getTrackPeak (0);
    };

    const float post = run (false);
    const float pre  = run (true);

    // Post: 0.1 (the -20 dB fader) x 0.7071 (centre pan) per channel.
    CHECK (post == Approx (0.1f * kCentre).margin (0.01f));
    // Pre: the fader and pan have not happened yet at the tap point.
    CHECK (pre == Approx (1.0f).margin (0.01f));
}

TEST_CASE ("Monitor section shapes the output but not the meters")
{
    // A hard-left DC signal: L carries it, R is silent. That asymmetry is what
    // lets each monitor mode prove itself - mono folds it into both sides at
    // half level, R-solo silences everything, DIM scales it down.
    auto run = [] (bool mono, bool dim, int solo, bool reference, float referenceDb,
                   float& outL, float& outR, float& meterPeak)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
        tv.pan = -1.0f;   // hard left
        ClipVoice cv;
        cv.sample        = makeDc (5.0, 1.0f);
        cv.startSeconds  = 0.0;
        cv.lengthSeconds = 5.0;
        cv.gain          = 1.0f;
        tv.clips.push_back (std::move (cv));
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.setMonitorMono (mono);
        engine.setMonitorDim (dim);
        engine.setMonitorSolo (solo);
        engine.setMonitorReference (reference, referenceDb);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();

        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 8; ++b) engine.process (buf);   // past the pan ramp

        outL = std::abs (buf.getSample (0, kBlock - 1));
        outR = std::abs (buf.getSample (1, kBlock - 1));
        meterPeak = engine.getTrackPeak (0);
    };

    float l = 0, r = 0, meter = 0;

    run (false, false, 0, false, -20.0f, l, r, meter);
    const float refL = l;
    REQUIRE (refL > 0.5f);
    CHECK (r == Approx (0.0f).margin (1e-4f));

    SECTION ("mono folds both sides to (L+R)/2, meters untouched")
    {
        run (true, false, 0, false, -20.0f, l, r, meter);
        CHECK (l == Approx (refL * 0.5f).margin (0.01f));
        CHECK (r == Approx (refL * 0.5f).margin (0.01f));
        CHECK (meter == Approx (refL).margin (0.01f));   // the meter still sees the true mix
    }

    SECTION ("DIM drops the output 20 dB")
    {
        run (false, true, 0, false, -20.0f, l, r, meter);
        CHECK (l == Approx (refL * 0.1f).margin (0.005f));
    }

    SECTION ("reference applies the calibrated output attenuation without changing meters")
    {
        run (false, false, 0, true, -12.0f, l, r, meter);
        CHECK (l == Approx (refL * juce::Decibels::decibelsToGain (-12.0f)).margin (0.005f));
        CHECK (meter == Approx (refL).margin (0.01f));
    }

    SECTION ("R-solo on a hard-left signal is silence; L-solo doubles it into both ears")
    {
        run (false, false, 2, false, -20.0f, l, r, meter);
        CHECK (l == Approx (0.0f).margin (1e-4f));
        CHECK (r == Approx (0.0f).margin (1e-4f));

        run (false, false, 1, false, -20.0f, l, r, meter);
        CHECK (l == Approx (refL).margin (0.01f));
        CHECK (r == Approx (refL).margin (0.01f));
    }
}

TEST_CASE ("Physical output profiles map safely into JUCE's compact callback channels")
{
    juce::BigInteger active;
    active.setBit (0);
    active.setBit (1);
    active.setBit (6);
    active.setBit (7);

    CHECK (outputrouting::compactPairOffset (active, 0) == 0);
    CHECK (outputrouting::compactPairOffset (active, 6) == 2);
    CHECK (outputrouting::compactPairOffset (active, 2) == -1);
    CHECK (outputrouting::compactChannelOffset (active, 0) == 0);
    CHECK (outputrouting::compactChannelOffset (active, 6) == 2);
    CHECK (outputrouting::compactChannelOffset (active, 2) == -1);

    active.clearBit (7);
    CHECK (outputrouting::compactPairOffset (active, 6) == -1);
    CHECK (outputrouting::pairsOverlap (0, 1));
    CHECK_FALSE (outputrouting::pairsOverlap (0, 2));
}

TEST_CASE ("Offline render parks and restores calibrated monitor reference level")
{
    auto st = std::make_unique<EngineState>();
    TrackVoice tv;
    tv.isMidi = false;
    tv.audible = true;
    tv.outputIndex = -1;
    ClipVoice cv;
    cv.sample        = makeDc (1.0, 1.0f);
    cv.startSeconds  = 0.0;
    cv.lengthSeconds = 1.0;
    tv.clips.push_back (std::move (cv));
    st->tracks.push_back (std::move (tv));
    st->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.setMonitorReference (true, -24.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));

    const auto rendered = renderProject (engine, kRate, kBlock, 0.25, false);
    CHECK (rendered.getMagnitude (0, rendered.getNumSamples() - kBlock, kBlock) > 0.5f);
    CHECK (engine.getMonitorReference());
    CHECK (engine.getMonitorReferenceDb() == Approx (-24.0f));
}

TEST_CASE ("Correlation meter reads +1 mono, -1 inverted, and silence as +1")
{
    // Two tracks of the same DC signal; the second track's polarity flip turns
    // a perfectly correlated master into a perfectly ANTI-correlated one when
    // they are panned hard apart.
    auto run = [] (bool hardPan, bool invertSecond)
    {
        auto st = std::make_unique<EngineState>();
        for (int i = 0; i < 2; ++i)
        {
            TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;
            tv.pan = hardPan ? (i == 0 ? -1.0f : 1.0f) : 0.0f;
            if (i == 1) tv.invertPol = invertSecond;
            ClipVoice cv;
            cv.sample        = makeDc (5.0, 1.0f);
            cv.startSeconds  = 0.0;
            cv.lengthSeconds = 5.0;
            cv.gain          = 1.0f;
            tv.clips.push_back (std::move (cv));
            st->tracks.push_back (std::move (tv));
        }
        st->renderOrder = { 0, 1 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();
        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 8; ++b) engine.process (buf);
        return engine.getMasterCorrelation();
    };

    SECTION ("identical L and R correlate at +1")
    {
        CHECK (run (false, false) == Approx (1.0f).margin (0.01f));
    }

    SECTION ("hard-panned with one side inverted correlates at -1")
    {
        CHECK (run (true, true) == Approx (-1.0f).margin (0.01f));
    }

    SECTION ("silence reports +1, not jitter")
    {
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        juce::AudioBuffer<float> buf (2, kBlock);
        engine.process (buf);
        CHECK (engine.getMasterCorrelation() == Approx (1.0f));
    }
}

TEST_CASE ("Export sample-rate conversion preserves the signal")
{
    // A 1 kHz sine at 48 k, converted to 44.1 k. Frequency (not just level) is
    // the thing to check: a resampler with the ratio inverted would still
    // produce a plausible-looking buffer at the wrong pitch.
    constexpr double inRate = 48000.0, outRate = 44100.0, freq = 1000.0;
    const int inLen = (int) (0.5 * inRate);

    juce::AudioBuffer<float> in (1, inLen);
    for (int i = 0; i < inLen; ++i)
        in.setSample (0, i, (float) std::sin (2.0 * 3.14159265358979 * freq * i / inRate));

    const auto out = resampleBuffer (in, inRate, outRate);

    SECTION ("length follows the rate ratio")
    {
        const int expected = (int) std::ceil ((double) inLen * outRate / inRate);
        CHECK (std::abs (out.getNumSamples() - expected) <= 2);
    }

    SECTION ("matching rates are a no-op")
    {
        const auto same = resampleBuffer (in, inRate, inRate);
        CHECK (same.getNumSamples() == inLen);
    }

    SECTION ("the tone keeps its frequency and level")
    {
        // Count zero crossings over the settled middle of the buffer; a 1 kHz
        // tone crosses 2000 times a second whatever the sample rate.
        const int from = out.getNumSamples() / 4, to = out.getNumSamples() * 3 / 4;
        int crossings = 0;
        float peak = 0.0f;
        for (int i = from + 1; i < to; ++i)
        {
            const float a = out.getSample (0, i - 1), b = out.getSample (0, i);
            if ((a < 0.0f) != (b < 0.0f)) ++crossings;
            peak = std::max (peak, std::abs (b));
        }
        const double seconds = (double) (to - from - 1) / outRate;
        CHECK ((double) crossings / seconds == Approx (2.0 * freq).margin (40.0));
        CHECK (peak == Approx (1.0f).margin (0.06f));
    }
}

TEST_CASE ("Export conversion rejects out-of-band energy without shifting transients", "[export-quality]")
{
    SECTION ("Downsampling removes frequencies above destination Nyquist")
    {
        juce::AudioBuffer<float> input (1, 24000);
        for (int i = 0; i < input.getNumSamples(); ++i)
            input.setSample (0, i, 0.5f * (float) std::sin (
                juce::MathConstants<double>::twoPi * 30000.0 * i / 96000.0));
        const auto output = resampleBuffer (input, 96000.0, 48000.0);
        REQUIRE (output.getNumSamples() == 12000);
        CHECK (output.getRMSLevel (0, 500, 11000) < 0.000035f); // >80 dB alias rejection
    }
    SECTION ("An aligned impulse stays at the same time and the ending is retained")
    {
        juce::AudioBuffer<float> input (2, 4800);
        input.clear();
        for (int channel = 0; channel < 2; ++channel)
        {
            input.setSample (channel, 480, 1.0f);
            input.setSample (channel, 4780, 0.5f);
        }
        const auto output = resampleBuffer (input, 48000.0, 96000.0);
        REQUIRE (output.getNumSamples() == 9600);
        const auto* samples = output.getReadPointer (0);
        const auto peak = std::max_element (samples, samples + 1500);
        CHECK (std::distance (samples, peak) == 960);
        CHECK (output.getSample (0, 9560) > 0.45f);
        for (int i = 0; i < output.getNumSamples(); ++i)
            REQUIRE (output.getSample (0, i) == Approx (output.getSample (1, i)));
    }
}

TEST_CASE ("Engine reports its own load")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    juce::AudioBuffer<float> buf (2, kBlock);

    SECTION ("an idle engine reports a small, sane load and no dropouts")
    {
        for (int i = 0; i < 32; ++i) engine.process (buf);

        const float load = engine.getCpuLoad();
        // Rendering silence must cost a small fraction of the block budget. The
        // bound is loose on purpose - this asserts "the number is plausible and
        // wired up", not a performance target that would flake on a busy CI box.
        CHECK (load >= 0.0f);
        CHECK (load < 0.9f);
        CHECK (engine.getOverrunCount() == 0);
    }

    SECTION ("the overrun counter is clearable")
    {
        for (int i = 0; i < 8; ++i) engine.process (buf);
        engine.clearOverrunCount();
        CHECK (engine.getOverrunCount() == 0);
    }
}

TEST_CASE ("Solo-safe keeps a track audible while others are soloed")
{
    // Two tracks of DC. Track 1 is "soloed", track 0 is not - but track 0 is
    // the stand-in for a reverb return, which must not go silent just because
    // the thing feeding it got soloed.
    auto run = [] (bool track0Audible)
    {
        auto st = std::make_unique<EngineState>();
        for (int i = 0; i < 2; ++i)
        {
            TrackVoice tv; tv.isMidi = false; tv.outputIndex = -1;
            // The snapshot is where solo is RESOLVED (see rebuildEngineState):
            // by the time the engine sees a track, audibility is already a
            // plain bool. Solo-safe is therefore an engine no-op by design -
            // what this checks is that the resolved flag is honoured.
            tv.audible = (i == 1) || track0Audible;
            ClipVoice cv;
            cv.sample        = makeDc (5.0, 1.0f);
            cv.startSeconds  = 0.0;
            cv.lengthSeconds = 5.0;
            cv.gain          = 1.0f;
            tv.clips.push_back (std::move (cv));
            st->tracks.push_back (std::move (tv));
        }
        st->renderOrder = { 0, 1 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.5);
        engine.play();
        // Several blocks first: a muted track's gain smoother RAMPS down from
        // wherever it was, so the very first block still contains most of the
        // signal. Measuring it would pass whether the mute worked or not.
        juce::AudioBuffer<float> buf (2, kBlock);
        float m = 0.0f;
        for (int b = 0; b < 8; ++b)
        {
            engine.process (buf);
            if (b == 7)
                for (int i = 0; i < kBlock; ++i)
                    m = std::max (m, std::abs (buf.getSample (0, i)));
        }
        return m;
    };

    const float gated = run (false);   // plain solo: only track 1 sounds
    const float safe  = run (true);    // solo-safe: both sound
    CHECK (gated > 0.1f);
    CHECK (safe > gated * 1.5f);       // the second track is genuinely added
}

TEST_CASE ("True-peak metering sees between the samples")
{
    // A sine at a quarter of the sample rate, phase-offset so no SAMPLE lands
    // on the crest. Sample peak under-reads it; a true-peak meter should not.
    // This is the exact case that makes exports clip while the meter looks fine.
    auto run = [] (double phase)
    {
        auto st = std::make_unique<EngineState>();
        TrackVoice tv; tv.isMidi = false; tv.audible = true; tv.outputIndex = -1;

        auto s = std::make_shared<LoadedSample>();
        const int n = (int) (2.0 * kRate);
        s->sampleRate = kRate;
        s->buffer.setSize (1, n);
        for (int i = 0; i < n; ++i)
            s->buffer.setSample (0, i, 0.9f * (float) std::sin (2.0 * 3.14159265358979
                                                               * (kRate / 4.0) * i / kRate + phase));

        ClipVoice cv;
        cv.sample        = s;
        cv.startSeconds  = 0.0;
        cv.lengthSeconds = 2.0;
        cv.gain          = 1.0f;
        tv.clips.push_back (std::move (cv));
        st->tracks.push_back (std::move (tv));
        st->renderOrder = { 0 };

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.seekSeconds (0.1);
        engine.play();

        juce::AudioBuffer<float> buf (2, kBlock);
        float samplePeak = 0.0f;
        for (int b = 0; b < 8; ++b)
        {
            engine.process (buf);
            for (int i = 0; i < kBlock; ++i)
                samplePeak = std::max (samplePeak, std::abs (buf.getSample (0, i)));
        }
        return std::make_pair (samplePeak, engine.getMasterTruePeak());
    };

    SECTION ("true peak is never below sample peak")
    {
        const auto [sp, tp] = run (0.0);
        CHECK (tp >= sp - 1.0e-4f);
    }

    SECTION ("it catches a crest the samples miss")
    {
        // Offset by an eighth of a cycle: every sample sits off the peak, so
        // sample peak under-reads by a measurable margin.
        const auto [sp, tp] = run (3.14159265358979 / 4.0);
        CHECK (tp > sp * 1.02f);
    }

    SECTION ("the hold clears")
    {
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        juce::AudioBuffer<float> buf (2, kBlock);
        engine.process (buf);
        engine.clearMasterTruePeak();
        CHECK (engine.getMasterTruePeak() == Approx (0.0f));
    }
}

// A stereo source panned hard right is where balance and stereo pan disagree
// most: balance THROWS AWAY the left channel's content, stereo pan moves it.
TEST_CASE ("Balance discards the far channel; stereo pan folds it in")
{
    // Content only in the left input channel, panned hard right.
    auto sample = makeStereoDc (5.0, 1.0f, 0.0f);

    SECTION ("balance mode silences everything")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (oneClip (sample, 1.0f));      // stereoPan defaults false
        engine.play();

        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 40; ++b) engine.process (buf);   // past the pan ramp

        // Left is turned down (its content goes with it); right carries the
        // right INPUT, which is silent. The signal is simply gone.
        CHECK (buf.getSample (0, 100) == Approx (0.0f).margin (0.02f));
        CHECK (buf.getSample (1, 100) == Approx (0.0f).margin (0.02f));
    }

    SECTION ("stereo mode keeps the content, moved right")
    {
        auto st = oneClip (sample, 1.0f);
        st->tracks[0].stereoPan = true;

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.play();

        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 40; ++b) engine.process (buf);

        // The left input sits at position 0 (centre) once panned fully right,
        // so it survives at the constant-power centre level on both sides.
        CHECK (buf.getSample (0, 100) == Approx (kCentre).margin (0.02f));
        CHECK (buf.getSample (1, 100) == Approx (kCentre).margin (0.02f));
    }
}

TEST_CASE ("Dual pan positions the two input channels independently")
{
    auto sample = makeStereoDc (5.0, 0.4f, 0.2f);

    auto render = [&] (float leftPosition, float rightPosition, bool automate = false)
    {
        auto state = oneClip (sample, 0.0f);
        state->tracks[0].dualPan = true;
        if (automate)
        {
            state->tracks[0].panLeft = -1.0f;
            state->tracks[0].panRight = 1.0f;
            state->tracks[0].panLeftAuto = { { 0.0, leftPosition, 0.0f } };
            state->tracks[0].panRightAuto = { { 0.0, rightPosition, 0.0f } };
        }
        else
        {
            state->tracks[0].panLeft = leftPosition;
            state->tracks[0].panRight = rightPosition;
        }

        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (state));
        engine.play();

        juce::AudioBuffer<float> output (2, kBlock);
        for (int block = 0; block < 40; ++block)
            engine.process (output);
        return std::pair<float, float> { output.getSample (0, 100),
                                         output.getSample (1, 100) };
    };

    SECTION ("unity defaults preserve the original stereo image")
    {
        const auto [left, right] = render (-1.0f, 1.0f);
        CHECK (left == Approx (0.4f).margin (0.02f));
        CHECK (right == Approx (0.2f).margin (0.02f));
    }

    SECTION ("crossing the controls swaps the image")
    {
        const auto [left, right] = render (1.0f, -1.0f);
        CHECK (left == Approx (0.2f).margin (0.02f));
        CHECK (right == Approx (0.4f).margin (0.02f));
    }

    SECTION ("matching positions collapses both inputs together")
    {
        const auto [left, right] = render (0.0f, 0.0f);
        CHECK (left == Approx (0.6f * kCentre).margin (0.02f));
        CHECK (right == Approx (0.6f * kCentre).margin (0.02f));
    }

    SECTION ("left and right automation lanes drive the controls independently")
    {
        const auto [left, right] = render (1.0f, -1.0f, true);
        CHECK (left == Approx (0.2f).margin (0.02f));
        CHECK (right == Approx (0.4f).margin (0.02f));
    }
}

// A send now has its own position in the return's stereo field. Hard-left means
// the return hears it on the left ONLY - which is what makes a send pan useful
// (a mono delay thrown to one side) rather than decorative.
TEST_CASE ("Send pan places the send in the return, not the track")
{
    auto st = oneClip (makeDc (5.0, 1.0f));   // track 0: centre, unity

    TrackVoice ret;                            // track 1: the return
    ret.isMidi = false;
    ret.audible = true;
    ret.gainDb = 0.0f;
    ret.pan = 0.0f;
    ret.outputIndex = -1;
    st->tracks.push_back (std::move (ret));

    // Track 0 stops feeding the master so the only thing we measure is the send.
    st->tracks[0].audible = false;
    SendTap tap;
    tap.destIndex = 1;
    tap.levelDb   = 0.0f;
    tap.preFader  = true;          // pre-fader, so the muted track still feeds it
    tap.pan       = -1.0f;         // hard left
    st->tracks[0].sends.push_back (tap);
    st->renderOrder = { 0, 1 };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 8; ++b) engine.process (buf);

    // The return is centre-panned, so a hard-left send arrives on L at the
    // constant-power centre level and is absent on R.
    CHECK (buf.getSample (0, 100) == Approx (kCentre).margin (0.03f));
    CHECK (buf.getSample (1, 100) == Approx (0.0f).margin (0.03f));
}

// Noise shaping is only worth offering if it MOVES the noise, so that is what
// this measures: the same dither noise, redistributed toward high frequencies.
TEST_CASE ("Noise shaping pushes the dither noise upward in frequency")
{
    constexpr int n = 8192;
    juce::AudioBuffer<float> silence (1, n);
    silence.clear();          // dither noise on its own, with no signal to hide it

    auto flat   = applyDither (silence, Dither::flat);
    auto shaped = applyDither (silence, Dither::shaped);

    // First-difference energy over total energy: a cheap high-frequency ratio.
    // White noise sits near 2.0; noise pushed upward goes well above it.
    auto hfRatio = [] (const juce::AudioBuffer<float>& b)
    {
        const float* x = b.getReadPointer (0);
        double diff = 0.0, total = 0.0;
        for (int i = 1; i < b.getNumSamples(); ++i)
        {
            const double d = (double) x[i] - x[i - 1];
            diff  += d * d;
            total += (double) x[i] * x[i];
        }
        return total > 0.0 ? diff / total : 0.0;
    };

    CHECK (hfRatio (shaped) > hfRatio (flat) * 1.5);

    // Shaped output is already quantised to the 16-bit grid, so the writer's own
    // rounding cannot add a second layer of error on top of the shaping.
    const float lsb = 1.0f / 32768.0f;
    const float* s = shaped.getReadPointer (0);
    for (int i = 0; i < n; ++i)
        REQUIRE (std::abs (s[i] / lsb - std::round (s[i] / lsb)) < 1.0e-3f);

    // Off means untouched, not "quietly still dithered".
    auto off = applyDither (silence, Dither::off);
    CHECK (off.getMagnitude (0, 0, n) == 0.0f);
}

// A VCA is a fader that moves other faders. What makes it different from a bus
// is that the member keeps its own routing, inserts and sends - only its LEVEL
// moves - which is why the engine adds the VCA's dB rather than summing audio.
TEST_CASE ("A VCA scales its members without carrying audio")
{
    auto build = [] (float vcaDb, bool assign)
    {
        auto st = oneClip (makeDc (5.0, 1.0f));   // track 0: the member

        TrackVoice vca;                            // track 1: the VCA
        vca.isMidi = false;
        vca.isVca  = true;
        vca.audible = true;
        vca.gainDb = vcaDb;
        vca.outputIndex = -1;
        st->tracks.push_back (std::move (vca));

        if (assign)
            st->tracks[0].vcaIndex = 1;

        // The VCA is deliberately absent from the render order: it produces no
        // audio, and including it would sum a cleared buffer into the master
        // every block for nothing.
        st->renderOrder = { 0 };
        return st;
    };

    auto settledLeft = [] (std::unique_ptr<EngineState> st)
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (st));
        engine.play();
        juce::AudioBuffer<float> buf (2, kBlock);
        for (int b = 0; b < 12; ++b) engine.process (buf);   // past the gain ramp
        return buf.getSample (0, 100);
    };

    const float unassigned = settledLeft (build (-6.0f, false));
    const float assigned   = settledLeft (build (-6.0f, true));

    // Unassigned: the VCA's fader is irrelevant.
    CHECK (unassigned == Approx (kCentre).margin (0.02f));
    // Assigned: -6 dB on the VCA is -6 dB on the member.
    CHECK (assigned == Approx (kCentre * juce::Decibels::decibelsToGain (-6.0f)).margin (0.02f));

    // And a VCA at unity changes nothing, which is the case people notice when
    // it is wrong.
    CHECK (settledLeft (build (0.0f, true)) == Approx (kCentre).margin (0.02f));
}

// Mute and send-level automation. Both are read per block from the same kind of
// breakpoint list the fader already uses - the point of this test is that the
// engine actually consults them.
TEST_CASE ("Mute automation silences a track mid-render")
{
    auto st = oneClip (makeDc (5.0, 1.0f));
    // Unmuted at the start, muted from 0.05 s on. Mute is a switch, so the
    // engine reads >= 0.5 rather than interpolating toward it.
    st->tracks[0].muteAuto = { { 0.0, 0.0f, 0.0f }, { 0.049, 0.0f, 0.0f },
                               { 0.05, 1.0f, 0.0f }, { 5.0, 1.0f, 0.0f } };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    engine.process (buf);                                  // block 0: audible
    CHECK (std::abs (buf.getSample (0, 400)) > 0.5f);

    for (int b = 0; b < 12; ++b) engine.process (buf);     // past the ramp
    CHECK (std::abs (buf.getSample (0, 100)) < 0.02f);
}

TEST_CASE ("Send level automation moves the send, not the track")
{
    auto st = oneClip (makeDc (5.0, 1.0f));
    st->tracks[0].audible = false;      // only the send reaches the master

    TrackVoice ret;
    ret.isMidi = false; ret.audible = true; ret.gainDb = 0.0f; ret.pan = 0.0f;
    ret.outputIndex = -1;
    st->tracks.push_back (std::move (ret));

    SendTap tap;
    tap.destIndex = 1;
    tap.preFader  = true;               // pre-fader, so the muted track still feeds it
    tap.levelDb   = -60.0f;             // the STATIC level is silent...
    tap.levelAuto = { { 0.0, 0.0f, 0.0f }, { 5.0, 0.0f, 0.0f } };   // ...the lane says unity
    st->tracks[0].sends.push_back (tap);
    st->renderOrder = { 0, 1 };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 8; ++b) engine.process (buf);

    // The lane wins: a 0 dB send into a centred return.
    CHECK (buf.getSample (0, 100) == Approx (kCentre).margin (0.03f));
}

// PFL listens BEFORE the fader, which is the whole difference from the solo we
// already had: a track faded down to nothing still arrives at full level.
TEST_CASE ("PFL listens before the fader and replaces the mix")
{
    auto st = oneClip (makeDc (5.0, 1.0f));
    st->tracks[0].gainDb = -60.0f;    // faded to effectively nothing
    st->tracks[0].pfl    = true;

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 12; ++b) engine.process (buf);

    // Full level, and unpanned: PFL taps before gain AND pan.
    CHECK (buf.getSample (0, 100) == Approx (1.0f).margin (0.03f));
    CHECK (buf.getSample (1, 100) == Approx (1.0f).margin (0.03f));
}

TEST_CASE ("Dedicated cue receives PFL without replacing the main mix")
{
    auto st = oneClip (makeDc (5.0, 1.0f));
    st->tracks[0].gainDb = -60.0f;    // main is nearly silent
    st->tracks[0].pfl    = true;       // cue still taps unity, pre-fader

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.setCueGainDb (-6.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> main (2, kBlock);
    juce::AudioBuffer<float> cue  (2, kBlock);
    for (int b = 0; b < 12; ++b)
        engine.process (main, &cue);

    // The faded main mix remains on outputs 1/2. The independent cue pair
    // hears the pre-fader signal at its own -6 dB level.
    CHECK (std::abs (main.getSample (0, 100)) < 0.01f);
    const float cueGain = juce::Decibels::decibelsToGain (-6.0f);
    CHECK (cue.getSample (0, 100) == Approx (cueGain).margin (0.03f));
    CHECK (cue.getSample (1, 100) == Approx (cueGain).margin (0.03f));
}

TEST_CASE ("Metronome subdivisions have distinct pulses, level and cue routing",
           "[engine][metronome]")
{
    auto render = [] (int subdivision, float levelDb, bool toCue)
    {
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        engine.setState (std::make_unique<EngineState>());
        engine.setMetronome (true);
        engine.setMetronomeSubdivision (subdivision);
        engine.setMetronomeLevelDb (levelDb);
        engine.setMetronomeToCue (toCue);
        engine.play();

        constexpr int total = (int) (kRate * 0.32);
        std::vector<float> main ((size_t) total), cue ((size_t) total);
        juce::AudioBuffer<float> mainBlock (2, kBlock), cueBlock (2, kBlock);
        int written = 0;
        while (written < total)
        {
            engine.process (mainBlock, &cueBlock);
            const int count = juce::jmin (kBlock, total - written);
            for (int i = 0; i < count; ++i)
            {
                main[(size_t) (written + i)] = mainBlock.getSample (0, i);
                cue[(size_t) (written + i)] = cueBlock.getSample (0, i);
            }
            written += count;
        }
        return std::pair { std::move (main), std::move (cue) };
    };

    auto peakNear = [] (const std::vector<float>& signal, double seconds)
    {
        const int centre = (int) std::round (seconds * kRate);
        float peak = 0.0f;
        for (int i = centre; i < juce::jmin ((int) signal.size(), centre + (int) (0.04 * kRate)); ++i)
            peak = juce::jmax (peak, std::abs (signal[(size_t) i]));
        return peak;
    };

    const auto beats = render (1, 0.0f, false);
    const auto triplets = render (3, 0.0f, false);
    const auto sixteenths = render (4, 0.0f, false);
    CHECK (peakNear (beats.first, 0.125) < 0.001f);
    CHECK (peakNear (triplets.first, 1.0 / 6.0) > 0.02f);
    CHECK (peakNear (sixteenths.first, 0.125) > 0.02f);
    CHECK (peakNear (sixteenths.first, 0.250) > 0.02f);

    const auto quiet = render (4, -12.0f, false);
    const float loudPeak = peakNear (sixteenths.first, 0.125);
    const float quietPeak = peakNear (quiet.first, 0.125);
    CHECK (quietPeak / loudPeak == Approx (juce::Decibels::decibelsToGain (-12.0f)).margin (0.02f));

    const auto routed = render (1, 0.0f, true);
    CHECK (peakNear (routed.first, 0.0) < 0.001f);
    CHECK (peakNear (routed.second, 0.0) > 0.02f);
}

TEST_CASE ("Without PFL the fader still applies")
{
    auto st = oneClip (makeDc (5.0, 1.0f));
    st->tracks[0].gainDb = -60.0f;

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (st));
    engine.play();

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int b = 0; b < 12; ++b) engine.process (buf);
    CHECK (std::abs (buf.getSample (0, 100)) < 0.01f);
}

TEST_CASE ("Background decode matches an inline load and honours cancellation",
           "[io][import]")
{
    constexpr int n = 48000;
    juce::AudioBuffer<float> source (2, n);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < n; ++i)
            source.setSample (c, i, std::sin ((float) i * 0.01f) * (c == 0 ? 0.8f : 0.4f));

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-import-decode", ".wav");
    REQUIRE (writeWav24 (source, kRate, file));

    SampleCache::Config config;
    SampleCache cache (config);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    SECTION ("a worker decode is sample-for-sample what the cache would have loaded")
    {
        auto inline_ = cache.getOrLoad ("inline", file);
        auto worker = SampleCache::decode (formats, file, config);
        REQUIRE (inline_ != nullptr);
        REQUIRE (worker != nullptr);
        CHECK (worker->getNumChannels() == inline_->getNumChannels());
        CHECK (worker->getNumSamples() == inline_->getNumSamples());
        CHECK (worker->sampleRate == Approx (inline_->sampleRate));
        CHECK (worker->lengthSeconds == Approx (inline_->lengthSeconds));
        for (int c = 0; c < inline_->getNumChannels(); ++c)
            for (juce::int64 i = 0; i < inline_->getNumSamples(); i += 97)
                REQUIRE (worker->sampleAt (c, i) == Approx (inline_->sampleAt (c, i)));
    }

    SECTION ("progress runs forward to completion")
    {
        std::vector<float> seen;
        auto worker = SampleCache::decode (formats, file, config, {},
                                           [&seen] (float f) { seen.push_back (f); });
        REQUIRE (worker != nullptr);
        REQUIRE_FALSE (seen.empty());
        CHECK (seen.back() == Approx (1.0f));
        for (std::size_t i = 1; i < seen.size(); ++i)
            CHECK (seen[i] >= seen[i - 1]);
    }

    SECTION ("cancelling yields nothing rather than a half-decoded sample")
    {
        auto worker = SampleCache::decode (formats, file, config, [] { return true; });
        CHECK (worker == nullptr);
    }

    SECTION ("adopt publishes a prepared sample under a Source id")
    {
        auto worker = SampleCache::decode (formats, file, config);
        REQUIRE (worker != nullptr);
        CHECK_FALSE (cache.isLoaded ("prepared"));
        CHECK (cache.getIfLoaded ("prepared") == nullptr);
        cache.adopt ("prepared", worker);
        CHECK (cache.isLoaded ("prepared"));
        CHECK (cache.getIfLoaded ("prepared") == worker);
        // A later request for that id must return the adopted object, not a
        // second decode - that is what keeps clip length and audio in step,
        // and it is what makes a project preload turn the snapshot build into
        // pure cache hits.
        CHECK (cache.getOrLoad ("prepared", juce::File()) == worker);
    }

    SECTION ("a preloaded id is a cache hit even when the file is gone")
    {
        auto worker = SampleCache::decode (formats, file, config);
        REQUIRE (worker != nullptr);
        cache.adopt ("gone", worker);
        auto moved = file.getSiblingFile ("dishsoap-import-moved.wav");
        // Whatever happens to the path afterwards, the adopted decode stands:
        // rebuilding the engine snapshot must not re-read the disk.
        CHECK (cache.getOrLoad ("gone", moved) == worker);
        CHECK_FALSE (cache.isLoaded ("never-adopted"));
    }

    SECTION ("a latency-sensitive lookup never decodes a cold file")
    {
        CHECK (cache.getIfLoaded ("cold") == nullptr);
        CHECK_FALSE (cache.isLoaded ("cold"));
        // The file is valid, but getIfLoaded deliberately has no file argument:
        // paint, gesture and engine-snapshot paths cannot accidentally turn a
        // miss into message-thread filesystem work.
        CHECK (file.existsAsFile());
        CHECK (cache.getIfLoaded ("cold") == nullptr);
        CHECK_FALSE (cache.isLoaded ("cold"));
    }

    file.deleteFile();
}

TEST_CASE ("Import wording stays honest about what happened", "[io][import]")
{
    using namespace dishsoap::audio_import;

    SECTION ("cancelling never claims a partial import")
    {
        Summary s; s.cancelled = true; s.imported = 0;
        CHECK (describeOutcome (s).contains ("cancelled"));
        CHECK (describeOutcome (s).contains ("nothing was added"));
    }

    SECTION ("counts and placement are reported")
    {
        Summary s; s.imported = 3; s.createdTracks = true;
        CHECK (describeOutcome (s) == "Imported 3 files on new tracks.");
        Summary one; one.imported = 1;
        CHECK (describeOutcome (one) == "Imported 1 file in sequence.");
    }

    SECTION ("a partial failure names both halves")
    {
        Summary s; s.imported = 2; s.failed = 1;
        const auto text = describeOutcome (s);
        CHECK (text.contains ("Imported 2 files"));
        CHECK (text.contains ("1 file couldn't be read"));
    }

    SECTION ("total failure does not say it imported anything")
    {
        Summary s; s.failed = 2;
        CHECK (describeOutcome (s) == "Couldn't read 2 files.");
    }

    SECTION ("no estimate is offered until one would mean something")
    {
        CHECK (describeRemaining (0.0, 0.0).contains ("estimating"));
        CHECK (describeRemaining (0.2, 0.5).contains ("estimating"));   // too early
        CHECK (describeRemaining (5.0, 0.01).contains ("estimating"));  // too little done
        CHECK (describeRemaining (10.0, 0.5).contains ("10s remaining"));
        CHECK (describeRemaining (60.0, 0.5).contains ("1m 0s remaining"));
        CHECK (describeRemaining (10.0, 1.0) == "almost done");
    }
}

TEST_CASE ("SampleCache keeps short sounds resident and streams long files")
{
    constexpr int page = 32768;
    constexpr int n = page * 10;
    juce::AudioBuffer<float> source (1, n);
    for (int i = 0; i < n; ++i)
        source.setSample (0, i, -0.8f + 0.15f * (float) (i / page));

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-stream-cache", ".wav");
    REQUIRE (writeWav24 (source, kRate, file));

    SampleCache::Config streamedConfig;
    streamedConfig.maxResidentBytes = 1;   // force the streaming path in a small test file
    streamedConfig.maxResidentSeconds = 0.001;
    streamedConfig.streamCacheBytes = 8LL * page * (int) sizeof (float);
    SampleCache streamedCache (streamedConfig);
    auto streamed = streamedCache.getOrLoad ("streamed", file);
    REQUIRE (streamed != nullptr);
    CHECK (streamed->isStreamed());
    CHECK (streamed->residentBytes() == 0);
    CHECK (streamed->getNumSamples() == n);
    CHECK (streamed->getNumChannels() == 1);
    CHECK (streamed->streamCacheCapacityBytes()
           == (size_t) (8LL * page * (int) sizeof (float)));

    // Page zero is warmed synchronously.
    CHECK (streamed->sampleAt (0, 100) == Approx (-0.8f).margin (2.0e-4f));

    // A realtime miss substitutes silence and raises one consumable latch;
    // repeated reads inside that missing region do not require a counter on
    // every sample. The engine turns this latch into a per-callback count.
    float missed[16] {};
    streamed->copySamplesAt (0, 9LL * page + 100, 16, missed);
    for (const float value : missed)
        CHECK (value == Approx (0.0f));
    CHECK (streamed->consumeStreamCacheMiss());
    CHECK_FALSE (streamed->consumeStreamCacheMiss());
    CHECK (streamed->streamProtectionLevel() == 1);
    CHECK (streamed->streamReadAheadPages() == 6); // eight slots keep two for current/edge pages

    // Two clips may use distant regions of the same Source at once. Pages that
    // collide in the hash still coexist in the four-way cache.
    const juce::int64 regionA = 1LL * page + 100;
    const juce::int64 regionB = 5LL * page + 100;
    streamed->requestReadAhead (regionA, 0);
    REQUIRE (streamed->waitForRange (regionA, 32, 2000));
    streamed->requestReadAhead (regionB, 0);
    REQUIRE (streamed->waitForRange (regionB, 32, 2000));
    CHECK (streamed->sampleAt (0, regionA) == Approx (-0.65f).margin (2.0e-4f));
    CHECK (streamed->sampleAt (0, regionB) == Approx (-0.05f).margin (2.0e-4f));

    // An arbitrary seek is satisfied by the background reader.
    const juce::int64 seek = 7LL * page + 100;
    streamed->requestReadAhead (seek);
    REQUIRE (streamed->waitForRange (seek, 512, 2000));
    CHECK (streamed->sampleAt (0, seek) == Approx (0.25f).margin (2.0e-4f));

    // A read straddling a page boundary stays continuous.
    const juce::int64 edge = 8LL * page - 4;
    streamed->requestReadAhead (edge);
    REQUIRE (streamed->waitForRange (edge, 16, 2000));
    for (int i = 0; i < 4; ++i)
        CHECK (streamed->sampleAt (0, edge + i) == Approx (0.25f).margin (2.0e-4f));
    for (int i = 4; i < 16; ++i)
        CHECK (streamed->sampleAt (0, edge + i) == Approx (0.4f).margin (2.0e-4f));

    // Explicit edit/export reads are blocking and exact, without changing the
    // shared playback object into a full-file resident decode.
    auto residentWindow = streamed->makeResidentRange (seek, 1024);
    REQUIRE (residentWindow != nullptr);
    CHECK_FALSE (residentWindow->isStreamed());
    CHECK (residentWindow->getNumSamples() == 1024);
    CHECK (residentWindow->sampleAt (0, 100) == Approx (0.25f).margin (2.0e-4f));
    CHECK (streamed->residentBytes() == 0);

    SampleCache::Config residentConfig;
    residentConfig.maxResidentBytes = 8LL * 1024 * 1024;
    residentConfig.maxResidentSeconds = 60.0;
    SampleCache residentCache (residentConfig);
    auto resident = residentCache.getOrLoad ("resident", file);
    REQUIRE (resident != nullptr);
    CHECK_FALSE (resident->isStreamed());
    CHECK (resident->residentBytes() == (size_t) n * sizeof (float));

    file.deleteFile();
}

TEST_CASE ("Streamed cache escalates read-ahead and prioritises real misses")
{
    constexpr int page = 32768;
    constexpr int pageCount = 40;
    juce::AudioBuffer<float> source (1, page * pageCount);
    for (int p = 0; p < pageCount; ++p)
        source.clear (0, p * page, page);
    for (int p = 0; p < pageCount; ++p)
        source.addSample (0, p * page + 100, 0.01f * (float) p);

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-adaptive-stream", ".wav");
    REQUIRE (writeWav24 (source, kRate, file));

    SampleCache::Config config;
    config.maxResidentBytes = 1;
    config.maxResidentSeconds = 0.001;
    config.streamCacheBytes = 24LL * page * (int) sizeof (float);
    SampleCache cache (config);
    auto streamed = cache.getOrLoad ("adaptive", file);
    REQUIRE (streamed != nullptr);
    REQUIRE (streamed->isStreamed());
    CHECK (streamed->streamProtectionLevel() == 0);
    CHECK (streamed->streamReadAheadPages() == 8);

    // Each independently consumed realtime miss raises protection one step.
    // The missed page goes through the urgent mailboxes rather than waiting
    // behind the speculative queue.
    for (int p : { 30, 31, 32 })
    {
        CHECK (streamed->sampleAt (0, (juce::int64) p * page + 100) == Approx (0.0f));
        CHECK (streamed->consumeStreamCacheMiss());
    }
    CHECK (streamed->streamProtectionLevel() == 3);
    CHECK (streamed->streamReadAheadPages() == 16);

    for (int p : { 30, 31, 32 })
    {
        const auto at = (juce::int64) p * page + 100;
        REQUIRE (streamed->waitForRange (at, 1, 2000));
        CHECK (streamed->sampleAt (0, at) == Approx (0.01f * (float) p).margin (2.0e-4f));
    }

    file.deleteFile();
}

TEST_CASE ("PlaybackEngine renders a prefetched streamed file after a seek")
{
    constexpr int page = 32768;
    constexpr int n = page * 12;
    juce::AudioBuffer<float> source (1, n);
    for (int i = 0; i < n; ++i)
        source.setSample (0, i, 0.1f * (float) (1 + i / page));

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-stream-engine", ".wav");
    REQUIRE (writeWav24 (source, kRate, file));

    SampleCache::Config config;
    config.maxResidentBytes = 1;
    config.maxResidentSeconds = 0.001;
    config.streamCacheBytes = 4LL * page * (int) sizeof (float);
    SampleCache cache (config);
    auto sample = cache.getOrLoad ("engine-stream", file);
    REQUIRE (sample != nullptr);
    REQUIRE (sample->isStreamed());

    const juce::int64 target = 6LL * page + 1000;
    sample->requestReadAhead (target);
    REQUIRE (sample->waitForRange (target, kBlock + 16, 2000));

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (oneClip (sample));
    engine.seekSeconds ((double) target / kRate);
    engine.play();

    juce::AudioBuffer<float> out (2, kBlock);
    engine.process (out);
    // Page 6 contains 0.7; a centred track applies the constant-power pan law.
    CHECK (out.getSample (0, 100) == Approx (0.7f * kCentre).margin (0.003f));
    CHECK (out.getSample (1, 100) == Approx (0.7f * kCentre).margin (0.003f));
    CHECK (engine.getDiskDropoutCount() == 0);

    // Force a miss on the same streamed Source, then let the next callback
    // consume its latch. The sticky counter is reset explicitly from the
    // transport performance readout.
    float missed[8] {};
    sample->copySamplesAt (0, 11LL * page + 100, 8, missed);
    engine.process (out);
    CHECK (engine.getDiskDropoutCount() == 1);
    CHECK (engine.getDiskProtectionLevel() >= 1);
    engine.clearDiskDropoutCount();
    CHECK (engine.getDiskDropoutCount() == 0);

    file.deleteFile();
}

namespace
{
    // An instrument that keeps a ledger of the notes it is sounding across
    // blocks and, like many third-party plug-ins, ignores all-notes-off. A
    // note only stops when it receives its own note-off.
    class NoteLedgerInstrument final : public juce::AudioProcessor
    {
    public:
        NoteLedgerInstrument()
            : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
        {}
        const juce::String getName() const override { return "Note ledger"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();
            for (const auto metadata : midi)
            {
                const auto m = metadata.getMessage();
                if (m.isNoteOn())       { sounding.insert ({ m.getChannel(), m.getNoteNumber() }); ++noteOns; }
                else if (m.isNoteOff()) sounding.erase ({ m.getChannel(), m.getNoteNumber() });
            }
        }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        std::set<std::pair<int, int>> sounding;
        int noteOns = 0;
    };

    // A MIDI effect that adds a fifth above every note and ends it with its
    // root - the shape of a chord or harmonizer effect.
    class FifthMidiEffect final : public juce::AudioProcessor
    {
    public:
        FifthMidiEffect() : AudioProcessor (BusesProperties()) {}
        const juce::String getName() const override { return "Fifth"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer& midi) override
        {
            juce::MidiBuffer out;
            for (const auto metadata : midi)
            {
                const auto m = metadata.getMessage();
                out.addEvent (m, metadata.samplePosition);
                if (m.isNoteOn())
                    out.addEvent (juce::MidiMessage::noteOn (m.getChannel(), m.getNoteNumber() + 7,
                                                             m.getVelocity()), metadata.samplePosition);
                else if (m.isNoteOff())
                    out.addEvent (juce::MidiMessage::noteOff (m.getChannel(), m.getNoteNumber() + 7),
                                  metadata.samplePosition);
            }
            midi.swapWith (out);
        }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return true; }
        bool isMidiEffect() const override { return true; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    std::unique_ptr<EngineState> ledgerState (std::shared_ptr<NoteLedgerInstrument> instrument,
                                              bool instrumentBypassed,
                                              std::shared_ptr<FifthMidiEffect> effect = {},
                                              bool effectBypassed = false)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.outputIndex = -1;
        NoteEvent low;  low.startSeconds = 0.0;  low.lengthSeconds = 10.0; low.note = 48; low.channel = 1;
        NoteEvent high; high.startSeconds = 0.0; high.lengthSeconds = 10.0; high.note = 60; high.channel = 3;
        track.notes = { low, high };
        if (effect != nullptr)
        {
            PluginSlot fx;
            fx.instance = effect;
            fx.stage = PluginStage::midifx;
            fx.bypassed = effectBypassed;
            track.plugins.push_back (std::move (fx));
        }
        PluginSlot slot;
        slot.instance = instrument;
        slot.stage = PluginStage::instrument;
        slot.bypassed = instrumentBypassed;
        track.plugins.push_back (std::move (slot));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    }
}

TEST_CASE ("Stopping ends every held instrument note, on every channel, even when the plug-in ignores all-notes-off",
           "[engine][plugins][midi][stuck-notes]")
{
    auto instrument = std::make_shared<NoteLedgerInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (ledgerState (instrument, false));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 4; ++i) engine.process (block);
    REQUIRE (instrument->sounding.size() == 2);   // channel 1 and channel 3

    engine.stop();
    engine.process (block);
    CHECK (instrument->sounding.empty());
}

TEST_CASE ("Bypassing an instrument mid-note releases its held notes", "[engine][plugins][midi][stuck-notes]")
{
    auto instrument = std::make_shared<NoteLedgerInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (ledgerState (instrument, false));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 4; ++i) engine.process (block);
    REQUIRE (instrument->sounding.size() == 2);

    engine.setState (ledgerState (instrument, true));
    engine.process (block);
    CHECK (instrument->sounding.empty());

    // Re-enabled later, nothing from before the bypass comes back.
    engine.setState (ledgerState (instrument, false));
    engine.process (block);
    CHECK (instrument->sounding.empty());
}

TEST_CASE ("Bypassing a MIDI effect mid-note ends the notes it generated", "[engine][plugins][midi][stuck-notes]")
{
    auto instrument = std::make_shared<NoteLedgerInstrument>();
    auto fifth = std::make_shared<FifthMidiEffect>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (ledgerState (instrument, false, fifth, false));
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    for (int i = 0; i < 4; ++i) engine.process (block);
    REQUIRE (instrument->sounding.size() == 4);   // two roots + two fifths

    // The effect is bypassed while its notes sound; the fifths' note-offs
    // will never come from it now.
    engine.setState (ledgerState (instrument, false, fifth, true));
    engine.process (block);
    CHECK (instrument->sounding.empty());
}

namespace
{
    // A synth with one level: 0.2 while any note is held, then a 2 s linear
    // release after the last note-off or an all-notes-off. All-sound-off cuts
    // it at once, as juce::Synthesiser-based instruments do.
    class ReleaseTailInstrument final : public juce::AudioProcessor
    {
    public:
        ReleaseTailInstrument()
            : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
        {}
        const juce::String getName() const override { return "Release tail"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();
            auto next = midi.cbegin();
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                for (; next != midi.cend() && (*next).samplePosition <= i; ++next)
                {
                    const auto m = (*next).getMessage();
                    if (m.isNoteOn())
                        held.insert ({ m.getChannel(), m.getNoteNumber() });
                    else if (m.isNoteOff())
                        held.erase ({ m.getChannel(), m.getNoteNumber() });
                    else if (m.isAllSoundOff())
                        { held.clear(); releaseLeft = 0; level = 0.0f; }
                    else if (m.isAllNotesOff())
                        held.clear();
                    if (held.empty() && (m.isNoteOff() || m.isAllNotesOff()) && level > 0.0f)
                        releaseLeft = releaseLength;
                    if (! held.empty())
                        releaseLeft = 0;
                }
                level = ! held.empty() ? 0.2f
                      : releaseLeft > 0 ? 0.2f * (float) releaseLeft-- / (float) releaseLength
                                        : 0.0f;
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.setSample (ch, i, level);
            }
        }
        double getTailLengthSeconds() const override { return 2.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

    private:
        static constexpr int releaseLength = (int) (2.0 * kRate);
        std::set<std::pair<int, int>> held;
        int releaseLeft = 0;
        float level = 0.0f;
    };

    // One MIDI track whose notes play through the built-in synth, or through
    // `instrument` when one is given.
    std::unique_ptr<EngineState> heldNoteState (double noteStart, double noteLength,
                                                std::shared_ptr<juce::AudioProcessor> instrument = {})
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.outputIndex = -1;
        NoteEvent note;
        note.startSeconds = noteStart;
        note.lengthSeconds = noteLength;
        note.note = 60;
        note.velocity = 0.8f;
        track.notes = { note };
        if (instrument != nullptr)
        {
            PluginSlot slot;
            slot.instance = std::move (instrument);
            slot.stage = PluginStage::instrument;
            track.plugins.push_back (std::move (slot));
        }
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    }

    float peakOf (const juce::AudioBuffer<float>& audio)
    {
        return juce::jmax (audio.getMagnitude (0, 0, audio.getNumSamples()),
                           audio.getMagnitude (1, 0, audio.getNumSamples()));
    }
}

TEST_CASE ("A render or playback that starts inside held notes starts them (note chase)",
           "[engine][midi][export][chase]")
{
    SECTION ("built-in synth, offline")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (heldNoteState (0.0, 8.0));
        const auto mix = renderProject (engine, kRate, kBlock, 0.5, false, {}, 6.0);
        CHECK (peakOf (mix) > 0.05f);
    }

    SECTION ("hosted instrument, offline: each held note once, ended where it ends")
    {
        auto instrument = std::make_shared<NoteLedgerInstrument>();
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        engine.setState (ledgerState (instrument, false));   // two notes, 0 s to 10 s

        renderProject (engine, kRate, kBlock, 0.1, false, {}, 6.0);
        CHECK (instrument->sounding.size() == 2);
        CHECK (instrument->noteOns == 2);

        // Chased again from 9.9 s, they end at 10 s inside the render.
        renderProject (engine, kRate, kBlock, 0.2, false, {}, 9.9);
        CHECK (instrument->noteOns == 4);
        CHECK (instrument->sounding.empty());

        // From the start, the notes play once, not once more as chased notes.
        renderProject (engine, kRate, kBlock, 0.1, false, {}, 0.0);
        CHECK (instrument->noteOns == 6);
        CHECK (instrument->sounding.size() == 2);
    }

    SECTION ("hosted instrument, playback started from a point inside the notes")
    {
        auto instrument = std::make_shared<NoteLedgerInstrument>();
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        engine.setState (ledgerState (instrument, false));
        juce::AudioBuffer<float> block (2, kBlock);
        engine.process (block);   // stopped
        engine.seekSeconds (6.0);
        engine.play();
        for (int i = 0; i < 4; ++i) engine.process (block);
        CHECK (instrument->sounding.size() == 2);
        CHECK (instrument->noteOns == 2);   // chased once, not per block
    }

    SECTION ("a note that has already ended is not started")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (heldNoteState (0.0, 2.0));
        const auto mix = renderProject (engine, kRate, kBlock, 0.5, false, {}, 6.0);
        CHECK (peakOf (mix) <= 0.0f);
    }
}

TEST_CASE ("Each offline render starts from silence, whatever the last one left sounding",
           "[engine][midi][export][chase]")
{
    SECTION ("built-in synth: a note cut off by the end of one render")
    {
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (heldNoteState (0.0, 3.0));
        REQUIRE (peakOf (renderProject (engine, kRate, kBlock, 1.0, false)) > 0.05f);
        // The note has ended by 5 s; nothing of the first render may remain.
        CHECK (peakOf (renderProject (engine, kRate, kBlock, 0.5, false, {}, 5.0)) <= 0.0f);
    }

    SECTION ("built-in synth: the live output after a render that ended inside a note")
    {
        // An analysis or export that stops inside a held note must not leave
        // its release tail playing on the speakers afterwards.
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (heldNoteState (0.0, 3.0));
        REQUIRE (peakOf (renderProject (engine, kRate, kBlock, 1.0, false)) > 0.05f);
        juce::AudioBuffer<float> block (2, kBlock);
        for (int i = 0; i < 4; ++i)
        {
            engine.process (block);   // live blocks after the render: stopped
            CHECK (peakOf (block) <= 0.0f);
        }
    }

    SECTION ("hosted instrument that only honours explicit note-offs")
    {
        auto instrument = std::make_shared<NoteLedgerInstrument>();
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        engine.setState (ledgerState (instrument, false));   // two notes, 0 s to 10 s
        renderProject (engine, kRate, kBlock, 1.0, false);
        REQUIRE (instrument->sounding.size() == 2);
        renderProject (engine, kRate, kBlock, 0.5, false, {}, 20.0);
        CHECK (instrument->sounding.empty());
    }

    SECTION ("hosted instrument still in its release when the next render starts")
    {
        // The app's audio callback stops the transport between renders, which
        // only releases notes; a long release used to ring into the next one.
        auto instrument = std::make_shared<ReleaseTailInstrument>();
        PlaybackEngine engine;
        engine.setMasterGainDb (0.0f);
        engine.prepare (kRate, kBlock);
        engine.setState (heldNoteState (0.0, 8.0, instrument));
        REQUIRE (peakOf (renderProject (engine, kRate, kBlock, 1.0, false)) > 0.1f);

        juce::AudioBuffer<float> block (2, kBlock);
        engine.process (block);   // a live block after the render: cut, not released
        CHECK (peakOf (block) <= 0.0f);

        // Live playback stopped inside the note: that release is still
        // ringing when the next render starts, which must not hear it.
        engine.seekSeconds (1.0);
        engine.play();
        engine.process (block);
        engine.stop();
        engine.process (block);
        REQUIRE (peakOf (block) > 0.1f);   // releasing
        CHECK (peakOf (renderProject (engine, kRate, kBlock, 0.5, false, {}, 10.0)) <= 0.0f);
    }
}

namespace
{
    // Writes a single full-scale sample at each note-on's position.
    class ClickInstrument final : public juce::AudioProcessor
    {
    public:
        ClickInstrument() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}
        const juce::String getName() const override { return "Click"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();
            for (const auto metadata : midi)
                if (metadata.getMessage().isNoteOn())
                    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                        buffer.setSample (ch, metadata.samplePosition, 1.0f);
        }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    // A pure delay that reports its delay as latency, like a lookahead limiter.
    class LatencyDelay final : public juce::AudioProcessor
    {
    public:
        explicit LatencyDelay (int samples)
            : AudioProcessor (BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              delay (samples)
        { setLatencySamples (samples); }
        const juce::String getName() const override { return "Latency delay"; }
        void prepareToPlay (double, int) override { line.assign ((size_t) (2 * delay), 0.0f); position = 0; }
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            if (line.empty()) prepareToPlay (0.0, 0);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    auto& slot = line[(size_t) (ch * delay + position)];
                    const float out = slot;
                    slot = buffer.getSample (ch, i);
                    buffer.setSample (ch, i, out);
                }
                position = (position + 1) % delay;
            }
        }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

    private:
        int delay = 1;
        std::vector<float> line;
        int position = 0;
    };
}

TEST_CASE ("Offline export starts on the timeline when the master chain has latency",
           "[engine][export][latency]")
{
    constexpr int latency = 480;
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    NoteEvent note; note.startSeconds = 0.01; note.lengthSeconds = 0.005; note.note = 60;
    track.notes = { note };
    PluginSlot instrument;
    instrument.instance = std::make_shared<ClickInstrument>();
    instrument.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrument));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PluginSlot limiter;
    limiter.instance = std::make_shared<LatencyDelay> (latency);
    limiter.stage = PluginStage::audiofx;
    state->masterPlugins.push_back (std::move (limiter));
    state->masterOutputLatencySamples = latency;   // as MainComponent computes it

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));

    constexpr double length = 0.05;
    const auto mix = renderProject (engine, kRate, kBlock, length, false);
    REQUIRE (mix.getNumSamples() == (int) (length * kRate));

    int loudest = -1;
    float peak = 0.0f;
    for (int i = 0; i < mix.getNumSamples(); ++i)
        if (std::abs (mix.getSample (0, i)) > peak) { peak = std::abs (mix.getSample (0, i)); loudest = i; }
    CHECK (peak > 0.05f);   // level is set by the default fader/pan; position is the point
    CHECK (loudest == (int) std::llround (0.01 * kRate));
}

TEST_CASE ("Stem export waits for a slow snapshot rebuild instead of rendering the previous stem",
           "[export][stems]")
{
    // The old wait gave up after 5 s and rendered anyway. A rebuild that takes
    // longer than a frame or two must still be waited for.
    std::atomic<bool> rebuilt { false };
    std::atomic<bool> finished { false };
    bool result = false;
    // The message loop must exist before the job posts to it: an earlier
    // test's ScopedJuceInitialiser_GUI deletes it, and a post with no message
    // manager is dropped (the job would then wait out its safety limit).
    juce::MessageManager::getInstance();
    std::thread job ([&]
    {
        result = waitForExportRebuild ([&] (int, bool)
                                       {
                                           juce::Thread::sleep (300);   // slow decode
                                           rebuilt = true;
                                       },
                                       3, false, [] { return false; });
        finished = true;
    });
    const auto deadline = juce::Time::getMillisecondCounter() + 10000;
    while (! finished && juce::Time::getMillisecondCounter() < deadline)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    job.join();
    CHECK (result);
    CHECK (rebuilt);
}

TEST_CASE ("Cancelling a stem export ends the rebuild wait and reports failure", "[export][stems]")
{
    std::atomic<bool> cancel { false };
    bool result = true;
    juce::MessageManager::getInstance();   // so the request is queued and only Cancel ends the wait
    std::thread job ([&]
    {
        // The message loop is not pumped, so the rebuild never runs.
        result = waitForExportRebuild ([] (int, bool) {}, 1, false, [&] { return cancel.load(); });
    });
    juce::Thread::sleep (120);
    cancel = true;
    job.join();
    CHECK_FALSE (result);
    // Let the queued (now harmless) rebuild run so it does not leak into later tests.
    juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
}

TEST_CASE ("A stem rebuild that cannot be posted fails at once instead of waiting", "[export][stems]")
{
    // With no message loop the request would be dropped and never run.
    juce::MessageManager::deleteInstance();
    bool ran = false;
    const auto started = juce::Time::getMillisecondCounter();
    CHECK_FALSE (waitForExportRebuild ([&] (int, bool) { ran = true; }, 0, false, [] { return false; }));
    CHECK (juce::Time::getMillisecondCounter() - started < 1000);
    CHECK_FALSE (ran);
}

TEST_CASE ("A plug-in being re-prepared is skipped by the audio thread, and MIDI still passes",
           "[engine][plugins][suspend]")
{
    // The message thread suspends a processor before releaseResources /
    // prepareToPlay; the engine must not call into it meanwhile.
    auto fifth = std::make_shared<FifthMidiEffect>();
    auto instrument = std::make_shared<NoteLedgerInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (ledgerState (instrument, false, fifth, false));

    fifth->suspendProcessing (true);       // MIDI effect mid-reconfiguration
    engine.play();
    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);
    // The effect was skipped (no added fifths) but its input notes still
    // reached the instrument, so nothing is lost or left without a note-off.
    CHECK (instrument->sounding.size() == 2);

    fifth->suspendProcessing (false);
    instrument->suspendProcessing (true);  // instrument mid-reconfiguration
    const auto before = instrument->sounding;
    engine.process (block);
    CHECK (instrument->sounding == before);   // not called while suspended
    instrument->suspendProcessing (false);
}

TEST_CASE ("Live MIDI from a controller is not rendered into an offline export", "[engine][export][midi]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.outputIndex = -1;
    PluginSlot instrument;
    instrument.instance = std::make_shared<ClickInstrument>();
    instrument.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (instrument));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));
    engine.setLiveTargetTrack (0);

    // A key pressed on a controller while the export runs.
    engine.pushLiveEvent (60, 0.9f, true);
    const auto mix = renderProject (engine, kRate, kBlock, 0.05, false);
    CHECK (mix.getMagnitude (0, 0, mix.getNumSamples()) == 0.0f);
}

TEST_CASE ("A clip that needs no resampling keeps its top end at an off-grid start",
           "[engine][clips][quality]")
{
    // Clip starts are musical times, so they rarely land on a whole sample.
    // At the project rate and normal speed that must not cost high frequencies.
    auto tone = std::make_shared<LoadedSample>();
    tone->sampleRate = kRate;
    tone->lengthSeconds = 0.5;
    tone->buffer.setSize (1, (int) (kRate * 0.5));
    for (int i = 0; i < tone->buffer.getNumSamples(); ++i)
        tone->buffer.setSample (0, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 20000.0 * i / kRate));

    auto rmsAt = [&] (double startSamples)
    {
        auto state = oneClip (tone);
        state->tracks[0].clips[0].startSeconds = startSamples / kRate;
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);
        engine.setState (std::move (state));
        engine.play();
        double sum = 0.0;
        int count = 0;
        juce::AudioBuffer<float> block (2, kBlock);
        for (int b = 0; b < (int) (0.4 * kRate) / kBlock; ++b)
        {
            block.clear();
            engine.process (block);
            if (b < 20) continue;   // skip the start-up ramp
            for (int i = 0; i < kBlock; ++i) { sum += block.getSample (0, i) * block.getSample (0, i); ++count; }
        }
        return std::sqrt (sum / count);
    };

    const double aligned = rmsAt (0.0);
    const double offGrid = rmsAt (0.4);
    REQUIRE (aligned > 0.0);
    CHECK (juce::Decibels::gainToDecibels (offGrid / aligned) > -0.1);
}

namespace
{
    // Rings on after any input, like a reverb tail: sound starts a slowly
    // decaying ring that only reset() clears.
    class RingingProcessor final : public juce::AudioProcessor
    {
    public:
        RingingProcessor()
            : AudioProcessor (BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

        const juce::String getName() const override { return "Ringing"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void reset() override { ring = 0.0f; }
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                float in = 0.0f;
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    in = std::max (in, std::abs (buffer.getSample (ch, i)));
                if (in > 0.0f)
                    ring = 1.0f;
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.addSample (ch, i, ring * 0.25f);
                ring *= 0.99999f;
            }
        }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        float ring = 0.0f;
    };

    // Takes longer than a 512-sample block lasts at 48 kHz (about 10.7 ms).
    class SlowProcessor final : public juce::AudioProcessor
    {
    public:
        SlowProcessor()
            : AudioProcessor (BusesProperties()
                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

        const juce::String getName() const override { return "Slow"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override
        {
            juce::Thread::sleep (15);
        }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };
}

TEST_CASE ("Each render starts its effects clean and hands them back clean",
           "[engine][render]")
{
    // One track: 50 ms of sound at the start, into an effect that rings on.
    auto ringing = std::make_shared<RingingProcessor>();
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.outputIndex = -1;
    ClipVoice clip;
    clip.sample = makeDc (0.05, 0.5f);
    clip.lengthSeconds = 0.05;
    track.clips.push_back (std::move (clip));
    PluginSlot insert;
    insert.instance = ringing;
    track.plugins.push_back (std::move (insert));
    state->tracks.push_back (std::move (track));
    state->renderOrder.push_back (0);

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));

    // The first render hears the sound, so the effect rings to its end.
    const auto first = renderProject (engine, kRate, kBlock, 0.5, false);
    CHECK (first.getMagnitude (0, first.getNumSamples() - kBlock, kBlock) > 0.1f);

    SECTION ("a render of a silent stretch is silent")
    {
        const auto second = renderProject (engine, kRate, kBlock, 0.5, false, {}, 2.0);
        CHECK (second.getMagnitude (0, 0, second.getNumSamples()) == 0.0f);
    }

    SECTION ("live playback after a render starts without its tail")
    {
        juce::AudioBuffer<float> live (2, kBlock);
        live.clear();
        engine.process (live);
        CHECK (live.getMagnitude (0, 0, kBlock) == 0.0f);
        CHECK (ringing->ring == 0.0f);
    }
}

TEST_CASE ("Engine counts overruns only on live blocks", "[engine][load]")
{
    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.outputIndex = -1;
    PluginSlot insert;
    insert.instance = std::make_shared<SlowProcessor>();
    track.plugins.push_back (std::move (insert));
    state->tracks.push_back (std::move (track));
    state->renderOrder.push_back (0);

    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::move (state));

    // A render runs as fast as it can on its own thread; its blocks have no
    // deadline, so a slow one is not a dropout.
    renderProject (engine, kRate, kBlock, 3.0 * kBlock / kRate, false);
    CHECK (engine.getOverrunCount() == 0);

    juce::AudioBuffer<float> live (2, kBlock);
    live.clear();
    engine.process (live);
    CHECK (engine.getOverrunCount() == 1);
}

TEST_CASE ("The playhead reads back a seek before the audio thread takes it",
           "[engine][transport]")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::make_unique<EngineState>());   // an empty project
    juce::AudioBuffer<float> block (2, kBlock);
    block.clear();
    engine.process (block);

    // An agent locates, then reads the transport back at once.
    engine.seekSeconds (12.5);
    CHECK (engine.getPlayheadSeconds() == Approx (12.5));

    engine.process (block);   // stopped: the playhead stays where it was put
    CHECK (engine.getPlayheadSeconds() == Approx (12.5).margin (1.0 / kRate));

    // Playback carries on from there.
    engine.play();
    for (int i = 0; i < 4; ++i)
        engine.process (block);
    CHECK (engine.getPlayheadSeconds() > 12.5);
    CHECK (engine.getPlayheadSeconds() <= 12.5 + 4.0 * kBlock / kRate + 1.0e-6);
}

TEST_CASE ("Master strip parameters say their units and name their choices",
           "[master-strip]")
{
    auto parameter = [] (juce::AudioProcessor& processor, const juce::String& id)
        -> juce::AudioProcessorParameter&
    {
        for (auto* p : processor.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p);
                withId != nullptr && withId->getParameterID() == id)
                return *p;
        FAIL ("no parameter " << id);
        return *processor.getParameters()[0];
    };

    LimiterProcessor limiter;
    CHECK (parameter (limiter, "gain").getLabel() == "dB");
    CHECK (parameter (limiter, "ceiling").getLabel() == "dB");
    CHECK (parameter (limiter, "release").getLabel() == "ms");

    CompressorProcessor compressor;
    CHECK (parameter (compressor, "threshold").getLabel() == "dB");
    CHECK (parameter (compressor, "attack").getLabel() == "ms");
    CHECK (parameter (compressor, "scfreq").getLabel() == "Hz");

    EqProcessor eq;
    CHECK (parameter (eq, "hp_freq").getLabel() == "Hz");
    CHECK (parameter (eq, "output").getLabel() == "dB");
    auto& slope = parameter (eq, "hp_slope");
    CHECK (slope.getAllValueStrings() == juce::StringArray { "12 dB/oct", "24 dB/oct" });
    CHECK (slope.getText (1.0f, 32) == "24 dB/oct");

    // A project saved when the slope was a 0-1 number reads back the same.
    juce::MemoryBlock state;
    slope.setValueNotifyingHost (1.0f);
    REQUIRE (eq.hpSteep());
    eq.getStateInformation (state);
    EqProcessor reloaded;
    auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    REQUIRE (xml != nullptr);
    for (auto* param : xml->getChildIterator())
        if (param->getStringAttribute ("id") == "hp_slope")
            param->setAttribute ("value", "1.0");   // how the old float stored it
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);
    reloaded.setStateInformation (old.getData(), (int) old.getSize());
    CHECK (reloaded.hpSteep());
}

TEST_CASE ("A new Dish Soap plug-in starts on the program it reports", "[plugins][programs]")
{
    auto description = [] (const char* maker)
    {
        juce::PluginDescription d;
        d.name = "Dish Soap Compressor";
        d.manufacturerName = maker;
        d.pluginFormatName = "VST3";
        return d;
    };
    auto threshold = [] (CompressorProcessor& p)
    {
        return p.getState().getRawParameterValue ("threshold")->load();
    };

    // Out of the box the processor names "Init" but runs its raw defaults.
    CompressorProcessor fresh;
    REQUIRE (fresh.getProgramName (fresh.getCurrentProgram()) == "Init");
    REQUIRE (threshold (fresh) == Approx (-18.0f));

    CHECK (PluginHost::startOnReportedProgram (fresh, description ("Dish Soap")));
    CHECK (threshold (fresh) == Approx (-12.0f));   // "Init"'s own setting

    // Someone else's plug-in keeps its own start-up.
    CompressorProcessor foreign;
    CHECK_FALSE (PluginHost::startOnReportedProgram (foreign, description ("Acme")));
    CHECK (threshold (foreign) == Approx (-18.0f));
}

TEST_CASE ("StreamedAudioFile safely serves concurrent readers across page evictions and prefetches evicted pages",
           "[io][stream][safety]")
{
    constexpr int page = 32768;
    constexpr int pageCount = 24;
    juce::AudioBuffer<float> source (1, page * pageCount);
    for (int p = 0; p < pageCount; ++p)
    {
        const float value = 0.02f * (float) (p + 1);
        for (int i = 0; i < page; ++i)
            source.setSample (0, p * page + i, value);
    }

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-stream-concurrent", ".wav");
    REQUIRE (writeWav24 (source, kRate, file));

    SampleCache::Config config;
    config.maxResidentBytes = 1;
    config.maxResidentSeconds = 0.001;
    // 8 slots (2 sets x 4 ways): pages 0, 2, 4, 6, 8, 10 all collide in set 0,
    // forcing frequent evictions while multiple reader threads access the cache.
    config.streamCacheBytes = 8LL * page * (int) sizeof (float);
    SampleCache cache (config);
    auto streamed = cache.getOrLoad ("concurrent-stream", file);
    REQUIRE (streamed != nullptr);
    REQUIRE (streamed->isStreamed());

    // 1. Evict page 0 by loading 4 other pages in set 0 (pages 2, 4, 6, 8),
    //    then prefetch page 0 via requestReadAhead (page 1 -> page 2, or
    //    specifically requestReadAhead(0, 4) where page 0 is urgent and page 2
    //    is requested via requestPage after eviction).
    for (int p : { 2, 4, 6, 8, 10 })
        REQUIRE (streamed->waitForRange ((juce::int64) p * page + 100, 16, 2000));
    // Page 2 was evicted by page 10 (different wanted[] slot: 2 % 8 != 10 % 8).
    // Requesting read-ahead from page 1 must re-enqueue page 2 via requestPage.
    streamed->requestReadAhead ((juce::int64) 1 * page, 4);
    REQUIRE (streamed->waitForRange ((juce::int64) 2 * page + 100, 16, 2000));
    CHECK (streamed->sampleAt (0, (juce::int64) 2 * page + 100) == Approx (0.06f).margin (2.0e-4f));

    // 2. Concurrent readers across 4 threads while evictions run continuously.
    std::atomic<bool> stop { false };
    std::atomic<bool> badValue { false };
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t)
    {
        readers.emplace_back ([&, t]
        {
            float scratch[256] {};
            for (int iter = 0; iter < 400 && ! stop.load (std::memory_order_relaxed); ++iter)
            {
                const int p = (iter * 2 + t * 4) % pageCount;
                const auto pos = (juce::int64) p * page + 512;
                streamed->requestReadAhead (pos, 2);
                streamed->copySamplesAt (0, pos, 256, scratch);
                const float expected = 0.02f * (float) (p + 1);
                for (float v : scratch)
                    if (v != 0.0f && std::abs (v - expected) > 5.0e-3f)
                        badValue.store (true, std::memory_order_relaxed);
            }
        });
    }
    for (auto& th : readers) th.join();
    CHECK_FALSE (badValue.load());

    file.deleteFile();
}

TEST_CASE ("Parallel track rendering acquires LauncherState once per block without racing",
           "[engine][launcher][safety]")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    for (int t = 0; t < 4; ++t)
    {
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.outputIndex = -1;
        state->tracks.push_back (std::move (track));
        state->renderOrder.push_back (t);
    }
    state->renderLevels.push_back ({ 0, 1, 2, 3 });
    engine.setState (std::move (state));
    engine.play();

    std::atomic<bool> done { false };
    std::thread publisher ([&]
    {
        for (int i = 0; i < 60 && ! done.load (std::memory_order_relaxed); ++i)
        {
            auto ls = std::make_unique<LauncherState>();
            ls->tracks.resize (4);
            engine.setLauncherState (std::move (ls));
            engine.collectGarbage();
            juce::Thread::sleep (1);
        }
    });

    juce::AudioBuffer<float> block (2, kBlock);
    for (int b = 0; b < 80; ++b)
        engine.process (block);

    done.store (true, std::memory_order_relaxed);
    publisher.join();
    engine.collectGarbage();
    CHECK (block.getMagnitude (0, 0, kBlock) == Approx (0.0f));
}

namespace
{
    // Records every MIDI event (with absolute sample timestamp) and processBlock
    // invocation count, while optionally outputting constant DC when any note is
    // sounding (useful for trim / polarity / HPF / follower / bypass tests).
    class EventTraceInstrument final : public juce::AudioProcessor
    {
    public:
        struct Event { juce::int64 sample = 0; bool isOn = false; int ch = 1; int note = 0; };

        explicit EventTraceInstrument (bool acceptsMidiIn = true, float dcLevel = 0.0f)
            : AudioProcessor (BusesProperties()
                                  .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                  .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              midiAccepted (acceptsMidiIn),
              dc (dcLevel)
        {}

        const juce::String getName() const override { return "EventTrace"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        bool acceptsMidi() const override { return midiAccepted; }
        bool producesMidi() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            ++processCalls;
            for (const auto meta : midi)
            {
                const auto msg = meta.getMessage();
                const auto absSample = totalSamples + meta.samplePosition;
                if (msg.isNoteOn())
                {
                    events.push_back ({ absSample, true, msg.getChannel(), msg.getNoteNumber() });
                    sounding.insert ((msg.getChannel() << 8) | msg.getNoteNumber());
                }
                else if (msg.isNoteOff())
                {
                    events.push_back ({ absSample, false, msg.getChannel(), msg.getNoteNumber() });
                    sounding.erase ((msg.getChannel() << 8) | msg.getNoteNumber());
                }
                else if (msg.isAllNotesOff() || msg.isAllSoundOff())
                {
                    sounding.clear();
                }
            }
            if (dc != 0.0f)
            {
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    juce::FloatVectorOperations::fill (buffer.getWritePointer (ch),
                                                       dc, buffer.getNumSamples());
            }
            totalSamples += buffer.getNumSamples();
        }

        bool midiAccepted = true;
        float dc = 0.0f;
        int processCalls = 0;
        juce::int64 totalSamples = 0;
        std::vector<Event> events;
        std::set<int> sounding;
    };

    // Records the first sample index where main input and sidechain input are non-zero.
    class SidechainAlignProbe final : public juce::AudioProcessor
    {
    public:
        SidechainAlignProbe()
            : AudioProcessor (BusesProperties()
                                  .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                                  .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), true)
                                  .withOutput ("Output",    juce::AudioChannelSet::stereo(), true))
        {}

        const juce::String getName() const override { return "SidechainAlign"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        double getTailLengthSeconds() const override { return 0.0; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            const int n = buffer.getNumSamples();
            for (int i = 0; i < n; ++i)
            {
                if (firstMainSample < 0 && std::abs (buffer.getSample (0, i)) > 0.1f)
                    firstMainSample = totalSamples + i;
                if (firstKeySample < 0 && buffer.getNumChannels() >= 4
                    && std::abs (buffer.getSample (2, i)) > 0.1f)
                    firstKeySample = totalSamples + i;
            }
            totalSamples += n;
        }

        juce::int64 totalSamples = 0;
        juce::int64 firstMainSample = -1;
        juce::int64 firstKeySample = -1;
    };
}

TEST_CASE ("Back-to-back legato and overlapping same-pitch notes emit NoteOff before NoteOn",
           "[engine][midi][legato]")
{
    SECTION ("back-to-back touching notes across a block boundary")
    {
        auto inst = std::make_shared<EventTraceInstrument>();
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);

        const double boundarySec = (double) (2 * kBlock) / kRate;
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.notes.push_back ({ 0.0, boundarySec, 60, 0.9f, 1 });
        track.notes.push_back ({ boundarySec, boundarySec, 60, 0.9f, 1 });
        PluginSlot slot;
        slot.instance = inst;
        slot.stage = PluginStage::instrument;
        track.plugins.push_back (std::move (slot));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        engine.setState (std::move (state));
        engine.play();

        juce::AudioBuffer<float> block (2, kBlock);
        for (int b = 0; b < 3; ++b)
            engine.process (block);

        // At boundarySec (sample 2*kBlock), Note 1's NoteOff must precede Note 2's NoteOn,
        // and Note 2 must still be sounding on block 2.
        REQUIRE (inst->events.size() == 3);
        CHECK (inst->events[0].isOn);
        CHECK (inst->events[0].sample == 0);
        CHECK_FALSE (inst->events[1].isOn);
        CHECK (inst->events[1].sample == 2 * kBlock);
        CHECK (inst->events[2].isOn);
        CHECK (inst->events[2].sample == 2 * kBlock);
        CHECK (inst->sounding.size() == 1);

        // Block 4 ends Note 2 cleanly.
        for (int b = 0; b < 2; ++b)
            engine.process (block);
        CHECK (inst->sounding.empty());
    }

    SECTION ("overlapping same-pitch notes do not let Note 1's end kill Note 2")
    {
        auto inst = std::make_shared<EventTraceInstrument>();
        PlaybackEngine engine;
        engine.prepare (kRate, kBlock);

        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        // Note 1: [0, 3 blocks), Note 2: [1 block, 5 blocks)
        track.notes.push_back ({ 0.0, (double) (3 * kBlock) / kRate, 64, 0.9f, 1 });
        track.notes.push_back ({ (double) kBlock / kRate, (double) (4 * kBlock) / kRate, 64, 0.9f, 1 });
        PluginSlot slot;
        slot.instance = inst;
        slot.stage = PluginStage::instrument;
        track.plugins.push_back (std::move (slot));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        engine.setState (std::move (state));
        engine.play();

        juce::AudioBuffer<float> block (2, kBlock);
        // Render through 4 blocks (past Note 1's original end at block 3, before Note 2's end at block 5).
        for (int b = 0; b < 4; ++b)
            engine.process (block);

        REQUIRE (inst->events.size() == 3);
        CHECK_FALSE (inst->events[1].isOn);
        CHECK (inst->events[1].sample == kBlock);
        CHECK (inst->events[2].isOn);
        CHECK (inst->events[2].sample == kBlock);
        CHECK (inst->sounding.size() == 1);   // Note 2 survived past block 3!

        // Block 5 ends Note 2 cleanly.
        for (int b = 0; b < 2; ++b)
            engine.process (block);
        CHECK (inst->sounding.empty());
    }
}

TEST_CASE ("Launcher MIDI Beat-1 notes survive takeover and release on stop",
           "[engine][launcher][midi]")
{
    auto inst = std::make_shared<EventTraceInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    PluginSlot slot;
    slot.instance = inst;
    slot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));

    auto ls = std::make_unique<LauncherState>();
    ls->tracks.resize (1);
    LauncherSlotVoice clip;
    clip.scene = 0;
    clip.loopSeconds = 2.0;
    clip.notes.push_back ({ 0.0, 1.0, 60, 0.9f, 1 });
    ls->tracks[0].push_back (clip);
    engine.setLauncherState (std::move (ls));

    engine.setLaunchQuantum (2);   // instant
    engine.play();
    engine.launchSlot (0, 0);

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);        // Block 0: launches & emits Beat-1 noteOn
    REQUIRE (inst->sounding.size() == 1);
    engine.process (block);        // Block 1: must NOT kill Beat-1 note on session takeover!
    CHECK (inst->sounding.size() == 1);

    // Stopping the launcher scene releases the held MIDI note cleanly.
    engine.stopAllLauncher();
    engine.process (block);
    CHECK (inst->sounding.empty());
}

TEST_CASE ("Quantized MIDI notes never drop or double-trigger across IEEE-754 block boundaries",
           "[engine][midi][timing]")
{
    auto inst = std::make_shared<EventTraceInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    // 100 BPM sixteenth notes at 48 kHz / 512 samples exercise exact/near block boundaries.
    const double stepSec = 60.0 / 100.0 / 4.0;
    constexpr int numNotes = 128;
    for (int i = 0; i < numNotes; ++i)
        track.notes.push_back ({ i * stepSec, stepSec * 0.5, 60 + (i % 12), 0.8f, 1 });
    PluginSlot slot;
    slot.instance = inst;
    slot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));
    engine.play();

    const int blocks = (int) std::ceil ((numNotes * stepSec + 0.1) * kRate / kBlock);
    juce::AudioBuffer<float> block (2, kBlock);
    for (int b = 0; b < blocks; ++b)
        engine.process (block);

    int noteOns = 0, noteOffs = 0;
    for (const auto& e : inst->events)
        if (e.isOn) ++noteOns; else ++noteOffs;
    CHECK (noteOns == numNotes);
    CHECK (noteOffs == numNotes);
}

TEST_CASE ("Track input trim, polarity, HPF and follower apply to hosted-instrument MIDI tracks",
           "[engine][midi][input-stage]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto makeInstState = [] (float trimDb, bool invertPol, float hpHz, bool withFollower)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.trimDb = trimDb;
        track.invertPol = invertPol;
        track.hpHz = hpHz;
        track.pan = 0.0f;
        if (withFollower)
        {
            Modulator mod;
            mod.source = dsp::TrackModSource::follower;
            mod.bipolar = false;
            mod.attackMs = 1.0f;
            mod.releaseMs = 100.0f;
            mod.routes.push_back ({ ModRoute::Dest::trackGain, -1, -1, -1.0f, 0.0f });
            track.modulators.push_back (std::move (mod));
        }
        PluginSlot slot;
        slot.instance = std::make_shared<EventTraceInstrument> (true, 0.5f);
        slot.stage = PluginStage::instrument;
        track.plugins.push_back (std::move (slot));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    };

    juce::AudioBuffer<float> block (2, kBlock);
    engine.setState (makeInstState (0.0f, false, 0.0f, false));
    engine.play();
    engine.process (block);
    const float baseline = block.getSample (0, kBlock - 1);
    REQUIRE (baseline > 0.3f);

    // Trim (-6 dB) + Polarity invert flips sign and halves amplitude.
    engine.setState (makeInstState (-6.0206f, true, 0.0f, false));
    for (int i = 0; i < 4; ++i) engine.process (block);
    CHECK (block.getSample (0, kBlock - 1) == Approx (-baseline * 0.5f).margin (0.03f));

    // Input HPF blocks DC from the hosted instrument.
    engine.setState (makeInstState (0.0f, false, 200.0f, false));
    for (int i = 0; i < 20; ++i) engine.process (block);
    CHECK (std::abs (block.getSample (0, kBlock - 1)) < 0.02f);

    // Envelope follower reacts to the hosted instrument's audio and ducks track gain.
    engine.setState (makeInstState (0.0f, false, 0.0f, true));
    for (int i = 0; i < 12; ++i) engine.process (block);
    CHECK (block.getSample (0, kBlock - 1) < baseline * 0.65f);
}

TEST_CASE ("External sidechain key aligns without PDC offset when tracks carry PDC delay",
           "[engine][sidechain][pdc]")
{
    auto probe = std::make_shared<SidechainAlignProbe>();
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto makeImpulse = [] (int atSample)
    {
        auto s = std::make_shared<LoadedSample>();
        s->sampleRate = kRate;
        s->buffer.setSize (2, (int) kRate);
        s->buffer.clear();
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 8; ++i)
                s->buffer.setSample (ch, atSample + i, 1.0f);
        return s;
    };

    constexpr int pulseAt = 120;
    auto pulse = makeImpulse (pulseAt);
    auto state = std::make_unique<EngineState>();

    // Track 0: sidechain key source with 256 samples of PDC delay.
    TrackVoice keyTrack;
    keyTrack.audible = true;
    keyTrack.pdcDelaySamples = 256;
    {
        ClipVoice cv;
        cv.sample = pulse;
        cv.startSeconds = 0.0;
        cv.lengthSeconds = 0.5;
        keyTrack.clips.push_back (std::move (cv));
    }
    state->tracks.push_back (std::move (keyTrack));

    // Track 1: target track with matching 256 samples of PDC delay and a sidechained plugin.
    TrackVoice targetTrack;
    targetTrack.audible = true;
    targetTrack.pdcDelaySamples = 256;
    {
        ClipVoice cv;
        cv.sample = pulse;
        cv.startSeconds = 0.0;
        cv.lengthSeconds = 0.5;
        targetTrack.clips.push_back (std::move (cv));
    }
    PluginSlot sc;
    sc.instance = probe;
    sc.stage = PluginStage::audiofx;
    sc.sidechainSourceIndex = 0;
    sc.sidechainChannels = 2;
    sc.pluginBufferChannels = 4;
    targetTrack.plugins.push_back (std::move (sc));
    state->tracks.push_back (std::move (targetTrack));
    state->renderOrder = { 0, 1 };

    engine.setState (std::move (state));
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    for (int b = 0; b < 3; ++b)
        engine.process (block);

    REQUIRE (probe->firstMainSample == pulseAt);
    CHECK (probe->firstKeySample == probe->firstMainSample);
}

TEST_CASE ("Bypassed hosted instrument stays silent instead of falling back to SimpleSynth",
           "[engine][plugins][midi][bypass]")
{
    auto inst = std::make_shared<EventTraceInstrument> (true, 0.0f);
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.notes.push_back ({ 0.0, 1.0, 60, 1.0f, 1 });
    PluginSlot slot;
    slot.instance = inst;
    slot.stage = PluginStage::instrument;
    slot.bypassed = true;
    track.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));
    engine.setLiveTargetTrack (0);
    engine.play();
    engine.pushLiveMessage (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 110));

    juce::AudioBuffer<float> block (2, kBlock);
    for (int b = 0; b < 4; ++b)
    {
        engine.process (block);
        CHECK (peakOf (block) <= 0.0f);
    }
}

TEST_CASE ("MIDI-accepting audiofx on an audio track receives live MIDI and releases on stop and bypass",
           "[engine][plugins][fxmidi]")
{
    auto vocoder = std::make_shared<EventTraceInstrument> (true, 0.0f);
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto makeState = [&] (bool bypassed)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = false;   // audio track!
        track.audible = true;
        PluginSlot fx;
        fx.instance = vocoder;
        fx.stage = PluginStage::audiofx;
        fx.bypassed = bypassed;
        track.plugins.push_back (std::move (fx));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    };

    engine.setState (makeState (false));
    engine.setLiveTargetTrack (0);
    engine.play();
    engine.pushLiveMessage (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);
    CHECK (vocoder->sounding.size() == 1);

    // Bypass releases the held note in the MIDI-accepting audiofx.
    engine.setState (makeState (true));
    engine.process (block);
    CHECK (vocoder->sounding.empty());

    // Re-enable, hold a note, then Stop releases it too.
    engine.setState (makeState (false));
    engine.pushLiveMessage (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100));
    engine.process (block);
    REQUIRE (vocoder->sounding.size() == 1);
    engine.stop();
    engine.process (block);
    CHECK (vocoder->sounding.empty());
}

TEST_CASE ("Offline render suppresses PFL, metronome, browser preview and active launcher clips",
           "[engine][export][offline]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    // Track 0: silent arrangement, PFL enabled (would normally replace mix or leak!).
    TrackVoice t0;
    t0.audible = false;
    t0.pfl = true;
    {
        ClipVoice cv;
        cv.sample = makeDc (1.0, 0.9f);
        cv.startSeconds = 0.0;
        cv.lengthSeconds = 1.0;
        t0.clips.push_back (std::move (cv));
    }
    state->tracks.push_back (std::move (t0));
    // Track 1: silent arrangement, but has an active launcher clip.
    TrackVoice t1;
    t1.audible = true;
    state->tracks.push_back (std::move (t1));
    state->renderOrder = { 0, 1 };
    engine.setState (std::move (state));

    auto ls = std::make_unique<LauncherState>();
    ls->tracks.resize (2);
    LauncherSlotVoice lslot;
    lslot.scene = 0;
    lslot.sample = makeDc (1.0, 0.8f);
    lslot.loopSeconds = 1.0;
    ls->tracks[1].push_back (lslot);
    engine.setLauncherState (std::move (ls));

    // Turn on metronome, preview sample, and launch the session clip in live playback.
    engine.setMetronome (true);
    engine.startPreview (makeDc (1.0, 0.7f));
    engine.setLaunchQuantum (2);
    engine.play();
    engine.launchSlot (1, 0);
    juce::AudioBuffer<float> liveBlock (2, kBlock);
    engine.process (liveBlock);
    REQUIRE (peakOf (liveBlock) > 0.2f);

    // Offline render must produce pure silence (arrangement is silent on both audible tracks).
    const auto offlineMix = renderProject (engine, kRate, kBlock, 0.25, false);
    CHECK (peakOf (offlineMix) <= 0.0f);
}

TEST_CASE ("Stop and offline pass start call processBlock once per block on hosted instruments",
           "[engine][plugins][midi]")
{
    auto inst = std::make_shared<EventTraceInstrument>();
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);

    auto state = std::make_unique<EngineState>();
    TrackVoice track;
    track.isMidi = true;
    track.audible = true;
    track.notes.push_back ({ 0.0, 2.0, 60, 0.8f, 1 });
    PluginSlot slot;
    slot.instance = inst;
    slot.stage = PluginStage::instrument;
    track.plugins.push_back (std::move (slot));
    state->tracks.push_back (std::move (track));
    state->renderOrder = { 0 };
    engine.setState (std::move (state));

    juce::AudioBuffer<float> block (2, kBlock);
    engine.play();
    engine.process (block);
    CHECK (inst->processCalls == 1);

    engine.stop();
    engine.process (block);
    CHECK (inst->processCalls == 2);   // single processBlock on stop edge!
    CHECK (inst->sounding.empty());

    inst->processCalls = 0;
    engine.beginOfflineRender();
    engine.seekSeconds (0.0);
    engine.play();
    engine.process (block);
    engine.endOfflineRender();
    CHECK (inst->processCalls == 1);   // single processBlock on offline pass start!
}

TEST_CASE ("SimpleSynth allNotesOff clears sustain pedal so notes do not stick after stop",
           "[engine][synth][sustain]")
{
    SimpleSynth synth;
    synth.prepare (kRate);
    synth.handleController (juce::MidiMessage::controllerEvent (1, 64, 127));
    synth.noteOn (60, 0.9f, -1, 0, 1);
    synth.allNotesOff();

    // After allNotesOff(), sustain must be off: a new note that gets noteOff must release.
    synth.noteOn (62, 0.9f, -1, 0, 1);
    synth.noteOff (62, 1);

    juce::AudioBuffer<float> buf (2, kBlock);
    for (int i = 0; i < 40; ++i)
    {
        buf.clear();
        synth.render (buf, kBlock);
    }
    CHECK (peakOf (buf) < 1.0e-4f);
}

TEST_CASE ("Count-in clamps to bar boundary without firing Bar-1 downbeat click early",
           "[engine][metronome][countin]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.setBpm (120.0);   // 1 bar (4/4) = 2.0 s = 96000 samples (not a multiple of 512)
    engine.setTimeSig (4, 4);
    engine.setMetronome (true);
    engine.prepare (kRate, kBlock);
    engine.setState (std::make_unique<EngineState>());
    engine.setCountInBars (1);
    engine.requestCountIn();
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    int countInBlocks = 0;
    while (engine.isCountingIn() && countInBlocks < 400)
    {
        engine.process (block);
        ++countInBlocks;
    }
    REQUIRE_FALSE (engine.isCountingIn());
    // 96000 / 512 = 187.5 -> 188 blocks; the trailing 256 samples of block 188 must be silent
    // (no early bar-1 downbeat click at sample 256).
    CHECK (block.getMagnitude (0, 256, kBlock - 256) <= 1.0e-6f);

    // Very first playback block at playhead 0 must fire the bar-1 downbeat click.
    engine.process (block);
    CHECK (peakOf (block) > 0.05f);
}

TEST_CASE ("Re-auditioning the same cached preview sample restarts playback from sample 0",
           "[engine][preview]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setState (std::make_unique<EngineState>());

    auto sample = makeDc (0.01, 0.8f);   // 480 samples (< 1 block)
    engine.startPreview (sample);

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);
    REQUIRE (peakOf (block) > 0.1f);

    engine.process (block);
    REQUIRE (peakOf (block) <= 0.0f);    // finished playing

    // Re-publish the exact same shared_ptr<LoadedSample> -> must restart from 0.
    engine.startPreview (sample);
    engine.process (block);
    CHECK (peakOf (block) > 0.1f);
}

TEST_CASE ("Muting a VCA or automating VCA mute silences its member tracks",
           "[engine][vca][mute]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);

    auto makeVcaState = [] (bool vcaAudible, bool vcaAutoMuted)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice member;
        member.audible = true;
        member.vcaIndex = 1;
        {
            ClipVoice cv;
            cv.sample = makeDc (1.0, 0.8f);
            cv.startSeconds = 0.0;
            cv.lengthSeconds = 1.0;
            member.clips.push_back (std::move (cv));
        }
        state->tracks.push_back (std::move (member));

        TrackVoice vca;
        vca.isVca = true;
        vca.audible = vcaAudible;
        if (vcaAutoMuted)
            vca.muteAuto.push_back ({ 0.0, 1.0f });
        state->tracks.push_back (std::move (vca));
        state->renderOrder = { 0 };
        return state;
    };

    juce::AudioBuffer<float> block (2, kBlock);
    engine.setState (makeVcaState (true, false));
    engine.play();
    for (int i = 0; i < 4; ++i) engine.process (block);
    REQUIRE (peakOf (block) > 0.4f);

    // Static VCA mute silences member.
    engine.setState (makeVcaState (false, false));
    for (int i = 0; i < 12; ++i) engine.process (block);
    CHECK (peakOf (block) < 1.0e-4f);

    // Automated VCA mute silences member even when vca.audible is true.
    engine.setState (makeVcaState (true, true));
    for (int i = 0; i < 12; ++i) engine.process (block);
    CHECK (peakOf (block) < 1.0e-4f);
}

TEST_CASE ("captureInput honours a pending seek before process() runs",
           "[engine][record][seek]")
{
    PlaybackEngine engine;
    engine.prepare (kRate, kBlock);
    engine.setState (std::make_unique<EngineState>());
    engine.setPunch (true, 1.0, 2.0);
    engine.seekSeconds (1.25);   // pending seek — process() has NOT run yet!
    engine.startRecording();

    juce::AudioBuffer<float> input (2, kBlock);
    input.clear();
    engine.captureInput (input);

    CHECK (engine.isRecordCaptureActive());
    CHECK (engine.getRecordStartSeconds() == Approx (1.25).margin (1.0e-5));
}

TEST_CASE ("16-bit FLAC export honours dither off vs on", "[export][flac][dither]")
{
    juce::AudioBuffer<float> silent (2, 1024);
    silent.clear();
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const auto noDitherFile = tmp.getNonexistentChildFile ("dishsoap-flac-nodither", ".flac");
    const auto ditherFile   = tmp.getNonexistentChildFile ("dishsoap-flac-dither", ".flac");

    REQUIRE (writeFlac (silent, kRate, noDitherFile, 16, {}, 0));
    REQUIRE (writeFlac (silent, kRate, ditherFile,   16, {}, 1));

    juce::FlacAudioFormat flac;
    auto readPeak = [&] (const juce::File& f) -> float
    {
        std::unique_ptr<juce::AudioFormatReader> r (flac.createReaderFor (new juce::FileInputStream (f), true));
        REQUIRE (r != nullptr);
        juce::AudioBuffer<float> out (2, (int) r->lengthInSamples);
        r->read (&out, 0, out.getNumSamples(), 0, true, true);
        return peakOf (out);
    };
    CHECK (readPeak (noDitherFile) == Approx (0.0f));
    CHECK (readPeak (ditherFile) > 0.0f);

    noDitherFile.deleteFile();
    ditherFile.deleteFile();
}

TEST_CASE ("Direct-tap stem render trims cumulative tap latency so bus stems start aligned",
           "[engine][export][stems][latency]")
{
    // A 1-second clip with an impulse at sample 0, routed into a bus with 256 samples of captureLatencySamples
    // (simulated via PDC delay of 256 samples on the bus).
    auto impulse = std::make_shared<LoadedSample>();
    impulse->sampleRate = kRate;
    impulse->buffer.setSize (2, (int) kRate);
    impulse->buffer.clear();
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 16; ++i)
            impulse->buffer.setSample (ch, i, 0.8f);

    auto state = std::make_unique<EngineState>();
    TrackVoice src;
    src.audible = true;
    src.outputIndex = 1;
    {
        ClipVoice cv;
        cv.sample = impulse;
        cv.startSeconds = 0.0;
        cv.lengthSeconds = 0.5;
        src.clips.push_back (std::move (cv));
    }
    state->tracks.push_back (std::move (src));

    TrackVoice bus;
    bus.audible = true;
    bus.pdcDelaySamples = 256;
    bus.captureLatencySamples = 256;
    state->tracks.push_back (std::move (bus));
    state->renderOrder = { 0, 1 };

    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setExportTrackTap (1, false);
    engine.setState (std::move (state));
    REQUIRE (engine.getLastExportTrackTapLatencySamples() == 256);

    const auto stem = renderProject (engine, kRate, kBlock, 0.1, false);
    // Impulse must land right at sample 0 of the rendered stem (not delayed to sample 256).
    // Two -3 dB pan-law stages (source + bus) scale 0.8 -> 0.4.
    CHECK (std::abs (stem.getSample (0, 0)) == Approx (0.4f).margin (0.02f));
}

namespace
{
    struct SpyExternalMidiSink final : public ExternalMidiSink
    {
        struct Captured
        {
            int portSlot = -1;
            int forceChannel = 0;
            juce::MidiMessage msg;
        };
        std::vector<Captured> events;

        bool pushMessage (int portSlot, int forceChannel,
                          const juce::MidiMessage& message,
                          double) noexcept override
        {
            juce::MidiMessage remapped = message;
            if (forceChannel >= 1 && forceChannel <= 16
                && remapped.getRawDataSize() >= 2)
            {
                const juce::uint8 status = remapped.getRawData()[0] & 0xF0u;
                if (status >= 0x80u && status <= 0xE0u)
                    remapped.setChannel (forceChannel);
            }
            events.push_back ({ portSlot, forceChannel, remapped });
            return true;
        }
    };
}

TEST_CASE ("External hardware MIDI output streams notes, remaps channels, flushes on stop/port-change, suppresses SimpleSynth, and stays silent offline",
           "[engine][hardware-io][midi]")
{
    SpyExternalMidiSink spy;
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.prepare (kRate, kBlock);
    engine.setExternalMidiSink (&spy);

    auto makeMidiOutState = [] (int portSlot, int forceChannel, bool withNote)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.isMidi = true;
        track.audible = true;
        track.externalMidiPort = portSlot;
        track.externalMidiChannel = forceChannel;
        if (withNote)
            track.notes.push_back ({ 0.0, 1.0, 60, 0.9f, 1 });
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    };

    engine.setState (makeMidiOutState (0, 5, true));
    engine.play();

    juce::AudioBuffer<float> block (2, kBlock);
    engine.process (block);

    // SimpleSynth fallback must be suppressed when routing to external MIDI hardware.
    CHECK (peakOf (block) <= 0.0f);

    // NoteOn arrived on port 0 remapped to channel 5.
    bool sawNoteOnCh5 = false;
    for (const auto& ev : spy.events)
        if (ev.portSlot == 0 && ev.msg.isNoteOn() && ev.msg.getNoteNumber() == 60
            && ev.msg.getChannel() == 5)
            sawNoteOnCh5 = true;
    CHECK (sawNoteOnCh5);

    // Stopping while note 60 is held must flush NoteOff + AllNotesOff on port 0 / ch 5.
    spy.events.clear();
    engine.stop();
    engine.process (block);
    bool sawNoteOff = false, sawAllNotesOff = false;
    for (const auto& ev : spy.events)
    {
        if (ev.portSlot == 0 && ev.msg.isNoteOff() && ev.msg.getNoteNumber() == 60
            && ev.msg.getChannel() == 5)
            sawNoteOff = true;
        if (ev.portSlot == 0 && ev.msg.isAllNotesOff() && ev.msg.getChannel() == 5)
            sawAllNotesOff = true;
    }
    CHECK (sawNoteOff);
    CHECK (sawAllNotesOff);

    // Switching ports while a live note is held must send NoteOff to the OLD port.
    spy.events.clear();
    engine.setLiveTargetTrack (0);
    engine.pushLiveMessage (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100));
    engine.process (block);
    REQUIRE_FALSE (spy.events.empty());

    spy.events.clear();
    engine.setState (makeMidiOutState (1, 2, false));
    engine.process (block);
    bool releasedOnOldPort = false;
    for (const auto& ev : spy.events)
        if (ev.portSlot == 0 && ev.msg.isNoteOff() && ev.msg.getNoteNumber() == 64
            && ev.msg.getChannel() == 5)
            releasedOnOldPort = true;
    CHECK (releasedOnOldPort);

    // Offline render must never emit live external hardware MIDI.
    spy.events.clear();
    engine.setState (makeMidiOutState (0, 1, true));
    const auto offlineBuf = renderProject (engine, kRate, kBlock, 0.1, false);
    CHECK (spy.events.empty());
    CHECK (peakOf (offlineBuf) >= 0.0f);

    engine.setExternalMidiSink (nullptr);
}

TEST_CASE ("Hardware audio insert routes sends to non-overlapping physical outputs, blends returns, and bypasses offline",
           "[engine][hardware-io][audio-insert]")
{
    PlaybackEngine engine;
    engine.setMasterGainDb (0.0f);
    engine.setPanLaw (dsp::PanLaw::zeroDb);
    engine.prepare (kRate, kBlock);

    auto makeHwState = [] (int outCh, int inCh, int width, float sendG, float retG, float mix)
    {
        auto state = std::make_unique<EngineState>();
        TrackVoice track;
        track.audible = true;
        track.hwInsert.enabled = true;
        track.hwInsert.outChannel = outCh;
        track.hwInsert.inChannel = inCh;
        track.hwInsert.numChannels = width;
        track.hwInsert.sendGain = sendG;
        track.hwInsert.returnGain = retG;
        track.hwInsert.mix = mix;
        ClipVoice cv;
        cv.sample = makeDc (1.0, 0.8f);
        cv.startSeconds = 0.0;
        cv.lengthSeconds = 1.0;
        track.clips.push_back (std::move (cv));
        state->tracks.push_back (std::move (track));
        state->renderOrder = { 0 };
        return state;
    };

    // 6-channel physical device: 0/1 = Monitor, 2/3 = Hardware Insert, 4/5 = Cue.
    engine.setState (makeHwState (2, 2, 2, 0.5f, 1.0f, 0.75f));
    engine.play();

    juce::AudioBuffer<float> devIn (6, kBlock);
    devIn.clear();
    juce::FloatVectorOperations::fill (devIn.getWritePointer (2), 0.2f, kBlock);
    juce::FloatVectorOperations::fill (devIn.getWritePointer (3), -0.4f, kBlock);

    juce::AudioBuffer<float> devOut (6, kBlock);
    devOut.clear();
    juce::AudioBuffer<float> mainSlice (devOut.getArrayOfWritePointers(), 2, 0, kBlock);
    juce::AudioBuffer<float> cueSlice  (devOut.getArrayOfWritePointers() + 4, 2, 0, kBlock);

    engine.captureInput (devIn);
    engine.process (mainSlice, &cueSlice, &devOut, 0, 4);

    // Hardware send on ch 2/3 must carry 0.8 * 0.5 = 0.4.
    CHECK (devOut.getSample (2, kBlock - 1) == Approx (0.4f).margin (1.0e-4f));
    CHECK (devOut.getSample (3, kBlock - 1) == Approx (0.4f).margin (1.0e-4f));

    // Main mix receives dry (0.25 * 0.8 = 0.2) + wet (0.75 * return).
    // Left: 0.2 + 0.75 * 0.2 = 0.35; Right: 0.2 + 0.75 * (-0.4) = -0.10.
    CHECK (mainSlice.getSample (0, kBlock - 1) == Approx (0.35f).margin (1.0e-3f));
    CHECK (mainSlice.getSample (1, kBlock - 1) == Approx (-0.10f).margin (1.0e-3f));

    // Cue channels 4/5 stay clean.
    CHECK (peakOf (cueSlice) == Approx (0.0f));

    // Misconfigured send overlapping monitor (outCh = 0) must never write into monitor outputs.
    engine.setState (makeHwState (0, 2, 2, 1.0f, 1.0f, 1.0f));
    devIn.clear();
    devOut.clear();
    engine.captureInput (devIn);
    engine.process (mainSlice, &cueSlice, &devOut, 0, 4);
    CHECK (peakOf (mainSlice) == Approx (0.0f));   // 100% wet with silent return; send did NOT stomp main

    // Offline render bypasses hardware insert and preserves dry clip audio (0.8).
    engine.setState (makeHwState (2, 2, 2, 0.5f, 1.0f, 1.0f));
    const auto offlineBuf = renderProject (engine, kRate, kBlock, 0.05, false);
    CHECK (offlineBuf.getSample (0, offlineBuf.getNumSamples() - 1) == Approx (0.8f).margin (1.0e-3f));
}

TEST_CASE ("Hardware round-trip Ping accurately measures delayed loopback impulse across blocks",
           "[engine][hardware-io][ping]")
{
    constexpr int pingBlock = 128;
    constexpr int targetDelaySamples = 317;   // non-multiple of block size!

    PlaybackEngine engine;
    engine.prepare (kRate, pingBlock);
    engine.setState (std::make_unique<EngineState>());

    // Synthetic loopback delay ring between devOut[2] and devIn[2].
    std::vector<float> delayLine (4096, 0.0f);
    int writeIdx = 0;

    engine.startHardwarePing (2, 2);
    CHECK (engine.getHardwarePingResult().state == PlaybackEngine::HardwarePingResult::State::running);

    juce::AudioBuffer<float> devIn (4, pingBlock);
    juce::AudioBuffer<float> devOut (4, pingBlock);
    juce::AudioBuffer<float> mainSlice (devOut.getArrayOfWritePointers(), 2, 0, pingBlock);

    for (int blockIdx = 0; blockIdx < 20; ++blockIdx)
    {
        devIn.clear();
        // Read delayed loopback samples from `targetDelaySamples` ago.
        for (int i = 0; i < pingBlock; ++i)
        {
            const int readIdx = (writeIdx + i - targetDelaySamples + (int) delayLine.size())
                                % (int) delayLine.size();
            devIn.setSample (2, i, delayLine[(size_t) readIdx]);
        }

        devOut.clear();
        engine.captureInput (devIn);
        engine.process (mainSlice, nullptr, &devOut, 0, -1);

        // Push devOut[2] into the loopback delay ring for future callbacks.
        for (int i = 0; i < pingBlock; ++i)
            delayLine[(size_t) ((writeIdx + i) % (int) delayLine.size())] = devOut.getSample (2, i);
        writeIdx = (writeIdx + pingBlock) % (int) delayLine.size();

        const auto res = engine.getHardwarePingResult();
        if (res.state != PlaybackEngine::HardwarePingResult::State::running)
            break;
    }

    const auto result = engine.getHardwarePingResult();
    REQUIRE (result.state == PlaybackEngine::HardwarePingResult::State::complete);
    CHECK (result.latencySamples == targetDelaySamples);
    CHECK (result.peakLevel == Approx (0.5f).margin (0.01f));

    // Ping on a reserved monitor channel (0) must fail immediately without clicking monitors.
    engine.startHardwarePing (0, 2);
    devIn.clear();
    devOut.clear();
    engine.captureInput (devIn);
    engine.process (mainSlice, nullptr, &devOut, 0, -1);
    CHECK (engine.getHardwarePingResult().state == PlaybackEngine::HardwarePingResult::State::failed);
    CHECK (peakOf (mainSlice) == Approx (0.0f));

    // Ping with disconnected loopback (silence) times out cleanly to failed.
    engine.startHardwarePing (2, 2);
    for (int b = 0; b < 120; ++b)
    {
        devIn.clear();
        devOut.clear();
        engine.captureInput (devIn);
        engine.process (mainSlice, nullptr, &devOut, 0, -1);
        if (engine.getHardwarePingResult().state != PlaybackEngine::HardwarePingResult::State::running)
            break;
    }
    CHECK (engine.getHardwarePingResult().state == PlaybackEngine::HardwarePingResult::State::failed);
}

TEST_CASE ("DAWproject export and import round-trip tracks, audio/MIDI clips, tempo/meter maps, markers, sends, and automation",
           "[dawproject][export][import]")
{
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("dishsoap-dawproject-rt", "");
    tmp.createDirectory();
    const auto wavFile    = tmp.getChildFile ("lead_guitar.wav");
    const auto dawFile    = tmp.getChildFile ("session.dawproject");
    const auto extractDir = tmp.getChildFile ("extracted");

    // Write a real 24-bit stereo WAV file to embed.
    {
        juce::AudioBuffer<float> audio (2, 48000);
        for (int i = 0; i < 48000; ++i)
        {
            const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / 48000.0f);
            audio.setSample (0, i, s);
            audio.setSample (1, i, -s);
        }
        REQUIRE (writeWav (audio, 48000.0, wavFile, 24));
    }

    ProjectModel src;
    ProjectMetadata md;
    md.title = "Studio Session";
    md.artist = "Dish Soap Artist";
    src.setProjectMetadata (md);
    src.setMasterGainDb (-1.5f);
    src.setBpm (128.0);
    src.setTimeSig (4, 4);
    src.addTempoPoint (8.0, 140.0, true);
    src.addTimeSignaturePoint (8.0, 3, 4);
    src.addMarker (0.0, "Intro");
    src.addMarker (src.beatsToSeconds (8.0), "Chorus");

    auto gtrTrack = src.tracks().getChild (0);
    src.setTrackName (gtrTrack, "Lead Guitar");
    src.setTrackGainDb (gtrTrack, -3.0f);
    src.setTrackPan (gtrTrack, -0.5f);
    src.setTrackColour (gtrTrack, 0xFFE86A58u);

    auto synthTrack = src.addMidiTrack ("Synth Lead");
    src.setTrackGainDb (synthTrack, -6.0f);
    src.setTrackPan (synthTrack, 0.4f);
    src.setTrackMute (synthTrack, true);

    auto busTrack = src.addBusTrack ("Instruments");
    auto revTrack = src.addReturnTrack ("Reverb");
    src.setTrackOutput (gtrTrack, busTrack[ids::id].toString());
    auto sendNode = src.addSend (gtrTrack, revTrack[ids::id].toString());
    src.setSendLevelDb (sendNode, -9.0f);
    src.setSendPreFader (sendNode, false);

    // Audio clip with offset and fades + volume/pan automation.
    const auto audioSrcId = src.addAudioSource (wavFile);
    auto audioClip = src.addClip (gtrTrack, audioSrcId, 0.0, src.beatsToSeconds (4.0), "Guitar Riff");
    src.slipClipContent (audioClip, 0.25);
    src.setClipFades (audioClip, 0.1, 0.2, false);
    auto volLane = src.getOrCreateLane (gtrTrack, ids::gainDb);
    src.addAutomationPoint (volLane, 0.0, -3.0f);
    src.addAutomationPoint (volLane, src.beatsToSeconds (4.0), 0.0f);
    auto panLane = src.getOrCreateLane (gtrTrack, ids::pan);
    src.addAutomationPoint (panLane, 0.0, -0.5f);
    src.addAutomationPoint (panLane, src.beatsToSeconds (4.0), 0.5f);

    // MIDI clip with notes on channels 1 and 3.
    const auto midiSrcId = src.addMidiSource();
    auto midiSrc = src.getSourceById (midiSrcId);
    auto n1 = src.addNoteBeats (midiSrc, 60, 0.0, 1.0, 0.9f);
    auto n2 = src.addNoteBeats (midiSrc, 67, 1.5, 0.5, 0.6f);
    src.setNoteChannel (n2, 3);
    src.addClip (synthTrack, midiSrcId, src.beatsToSeconds (2.0), src.beatsToSeconds (4.0), "Lead Melody");

    const auto exp = dawproject::exportDawProject (src, dawFile);
    REQUIRE (exp.ok);
    CHECK (exp.tracksExported == 4);
    CHECK (exp.audioClipsExported == 1);
    CHECK (exp.midiClipsExported == 1);
    CHECK (exp.audioFilesEmbedded == 1);
    REQUIRE (dawFile.existsAsFile());

    // Verify ZIP archive structure.
    {
        juce::ZipFile zip (dawFile);
        CHECK (zip.getIndexOfFileName ("metadata.xml", true) >= 0);
        CHECK (zip.getIndexOfFileName ("project.xml", true) >= 0);
        bool hasAudioEntry = false;
        for (int i = 0; i < zip.getNumEntries(); ++i)
            if (zip.getEntry (i)->filename.startsWith ("audio/"))
                hasAudioEntry = true;
        CHECK (hasAudioEntry);
    }

    // Import into a clean ProjectModel.
    ProjectModel dst;
    const auto imp = dawproject::importDawProject (dst, dawFile, extractDir);
    REQUIRE (imp.ok);
    CHECK (imp.tracksImported == 4);
    CHECK (imp.audioClipsImported == 1);
    CHECK (imp.midiClipsImported == 1);
    CHECK (imp.audioFilesExtracted == 1);

    CHECK (dst.getProjectMetadata().title == "Studio Session");
    CHECK (dst.getProjectMetadata().artist == "Dish Soap Artist");
    CHECK (dst.getMasterGainDb() == Approx (-1.5f).margin (0.05f));
    CHECK (dst.tempoMap().bpmAtQuarter (0.0) == Approx (128.0));
    CHECK (dst.tempoMap().bpmAtQuarter (8.0) == Approx (140.0));
    CHECK (dst.timeSignatureMap().atQuarter (0.0).num == 4);
    CHECK (dst.timeSignatureMap().atQuarter (8.0).num == 3);
    REQUIRE (dst.state.getChildWithName (ids::Markers).getNumChildren() == 2);

    REQUIRE (dst.tracks().getNumChildren() == 4);
    const auto impGtr   = dst.tracks().getChild (0);
    const auto impSynth = dst.tracks().getChild (1);
    const auto impBus   = dst.tracks().getChild (2);
    const auto impRev   = dst.tracks().getChild (3);
    CHECK (impGtr[ids::name].toString() == "Lead Guitar");
    CHECK (impGtr[ids::kind].toString() == "audio");
    CHECK (ProjectModel::getTrackGainDb (impGtr) == Approx (-3.0f).margin (0.05f));
    CHECK (ProjectModel::getTrackPan (impGtr) == Approx (-0.5f).margin (0.01f));
    CHECK ((juce::uint32) (int) impGtr[ids::colour] == 0xFFE86A58u);
    CHECK (ProjectModel::getTrackOutput (impGtr) == impBus[ids::id].toString());
    REQUIRE (ProjectModel::getSends (impGtr).getNumChildren() == 1);
    CHECK (ProjectModel::getSends (impGtr).getChild (0)[ids::dest].toString() == impRev[ids::id].toString());
    CHECK ((float) ProjectModel::getSends (impGtr).getChild (0)[ids::level] == Approx (-9.0f).margin (0.05f));

    // Audio clip + extracted file + fades + automation.
    REQUIRE (impGtr.getChildWithName (ids::Clips).getNumChildren() == 1);
    const auto impAudioClip = impGtr.getChildWithName (ids::Clips).getChild (0);
    const auto impAudioSrc  = dst.getSourceById (impAudioClip[ids::contentRef].toString());
    REQUIRE (impAudioSrc.isValid());
    CHECK (juce::File (impAudioSrc[ids::file].toString()).existsAsFile());
    CHECK (dst.clipOffsetSeconds (impAudioClip) == Approx (0.25).margin (0.01));
    CHECK (dst.clipFadeInSeconds (impAudioClip) == Approx (0.1).margin (0.01));
    CHECK (dst.clipFadeOutSeconds (impAudioClip) == Approx (0.2).margin (0.01));
    CHECK (ProjectModel::getLane (impGtr, ids::gainDb).getNumChildren() == 2);
    CHECK (ProjectModel::getLane (impGtr, ids::pan).getNumChildren() == 2);

    // MIDI track + notes + channels.
    CHECK (impSynth[ids::kind].toString() == "midi");
    CHECK (ProjectModel::getTrackMute (impSynth));
    REQUIRE (impSynth.getChildWithName (ids::Clips).getNumChildren() == 1);
    const auto impMidiClip = impSynth.getChildWithName (ids::Clips).getChild (0);
    const auto impMidiSrc  = dst.getSourceById (impMidiClip[ids::contentRef].toString());
    const auto impNotes    = ProjectModel::getNotes (impMidiSrc);
    REQUIRE (impNotes.getNumChildren() == 2);
    CHECK ((int) impNotes.getChild (0)[ids::note] == 60);
    CHECK (ProjectModel::getNoteChannel (impNotes.getChild (0)) == 1);
    CHECK ((int) impNotes.getChild (1)[ids::note] == 67);
    CHECK (ProjectModel::getNoteChannel (impNotes.getChild (1)) == 3);

    tmp.deleteRecursively();
}

TEST_CASE ("DAWproject import handles Warps, decibel units, folder tracks, and blocks Zip-Slip traversal",
           "[dawproject][interop][security]")
{
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("dishsoap-dawproject-interop", "");
    tmp.createDirectory();
    const auto wavFile    = tmp.getChildFile ("loop.wav");
    const auto dawFile    = tmp.getChildFile ("thirdparty.dawproject");
    const auto extractDir = tmp.getChildFile ("extracted");

    {
        juce::AudioBuffer<float> audio (2, 1024);
        audio.clear();
        REQUIRE (writeWav (audio, 44100.0, wavFile, 16));
    }

    const juce::String thirdPartyXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<Project version=\"1.0\">"
        "  <Transport>"
        "    <Tempo id=\"t0\" unit=\"bpm\" value=\"110.0\"/>"
        "    <TimeSignature id=\"ts0\" numerator=\"4\" denominator=\"4\"/>"
        "  </Transport>"
        "  <Structure>"
        "    <Track id=\"f1\" name=\"Drums Folder\" contentType=\"tracks\">"
        "      <Track id=\"tr1\" name=\"Drum Loop\" contentType=\"audio\">"
        "        <Channel id=\"c1\" role=\"regular\" audioChannels=\"2\">"
        "          <Volume id=\"v1\" unit=\"decibel\" value=\"-6.0\"/>"
        "          <Pan id=\"p1\" min=\"-1.0\" max=\"1.0\" value=\"0.25\"/>"
        "        </Channel>"
        "      </Track>"
        "    </Track>"
        "  </Structure>"
        "  <Arrangement id=\"a1\">"
        "    <Lanes timeUnit=\"beats\">"
        "      <Lanes track=\"tr1\">"
        "        <Clips>"
        "          <Clip time=\"2.0\" duration=\"4.0\" name=\"Warped Loop\">"
        "            <Warps contentTimeUnit=\"seconds\">"
        "              <Audio channels=\"2\" sampleRate=\"44100\" duration=\"2.0\">"
        "                <File path=\"audio/loop.wav\" external=\"false\"/>"
        "              </Audio>"
        "            </Warps>"
        "          </Clip>"
        "          <Clip time=\"6.0\" duration=\"2.0\" name=\"Traversal Attack\">"
        "            <Audio channels=\"2\" sampleRate=\"44100\" duration=\"1.0\">"
        "              <File path=\"../../evil.wav\" external=\"false\"/>"
        "            </Audio>"
        "          </Clip>"
        "        </Clips>"
        "      </Lanes>"
        "    </Lanes>"
        "  </Arrangement>"
        "</Project>";

    {
        juce::ZipFile::Builder builder;
        const auto now = juce::Time::getCurrentTime();
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (
            thirdPartyXml.toRawUTF8(), thirdPartyXml.getNumBytesAsUTF8(), true),
            5, "project.xml", now);
        builder.addFile (wavFile, 0, "audio/loop.wav");
        builder.addFile (wavFile, 0, "../../evil.wav");
        juce::FileOutputStream out (dawFile);
        REQUIRE (out.openedOk());
        REQUIRE (builder.writeToStream (out, nullptr));
    }

    ProjectModel dst;
    const auto imp = dawproject::importDawProject (dst, dawFile, extractDir);
    REQUIRE (imp.ok);
    CHECK (imp.tracksImported == 1);
    CHECK (imp.audioClipsImported == 1);   // malicious traversal clip skipped!
    CHECK (imp.audioFilesExtracted == 1);
    CHECK_FALSE (tmp.getParentDirectory().getChildFile ("evil.wav").existsAsFile());

    // Folder + child audio track with decibel volume & signed pan.
    REQUIRE (dst.tracks().getNumChildren() == 2);
    CHECK (dst.tracks().getChild (0)[ids::kind].toString() == "folder");
    const auto drumTrack = dst.tracks().getChild (1);
    CHECK (ProjectModel::getTrackFolder (drumTrack) == dst.tracks().getChild (0)[ids::id].toString());
    CHECK (ProjectModel::getTrackGainDb (drumTrack) == Approx (-6.0f).margin (0.05f));
    CHECK (ProjectModel::getTrackPan (drumTrack) == Approx (0.25f).margin (0.01f));

    // Corrupt archive fails cleanly without touching existing model state.
    const auto badFile = tmp.getChildFile ("corrupt.dawproject");
    badFile.replaceWithText ("not a zip file");
    const auto badRes = dawproject::importDawProject (dst, badFile, extractDir);
    CHECK_FALSE (badRes.ok);
    CHECK (dst.tracks().getNumChildren() == 2);

    tmp.deleteRecursively();
}
