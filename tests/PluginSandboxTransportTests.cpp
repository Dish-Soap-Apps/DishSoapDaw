#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "hosting/PluginSandboxConfig.h"
#include "hosting/PluginSandboxEligibility.h"
#include "hosting/PluginSandboxProcess.h"
#include "hosting/PluginSandboxRecovery.h"
#include "hosting/PluginStateFingerprint.h"
#include "hosting/ClapPluginFormat.h"
#include "dsp/PluginSandboxTransport.h"

#include <cmath>
#include <limits>
#include <new>
#include <thread>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    void fill (juce::AudioBuffer<float>& buffer, float value)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), value,
                                               buffer.getNumSamples());
    }

    struct ChildGuard
    {
        juce::ChildProcess process;
        ~ChildGuard()
        {
            if (process.isRunning())
            {
                process.kill();
                process.waitForProcessToFinish (1000);
            }
        }
    };

    void createMapFile (const juce::File& file)
    {
        juce::FileOutputStream stream (file);
        REQUIRE (stream.openedOk());
        REQUIRE (stream.setPosition ((juce::int64) sizeof (dsp::PluginSandboxShared) - 1));
        stream.writeByte (0);
        stream.flush();
    }

    bool waitForStatus (const dsp::PluginSandboxShared& shared,
                        dsp::SandboxWorkerStatus wanted, int timeoutMs)
    {
        for (int elapsed = 0; elapsed < timeoutMs; ++elapsed)
        {
            const auto status = (dsp::SandboxWorkerStatus) shared.workerStatus.load (
                std::memory_order_acquire);
            if (status == wanted) return true;
            if (status == dsp::SandboxWorkerStatus::failed) return false;
            juce::Thread::sleep (1);
        }
        return false;
    }

    // A bundled plug-in to host: the one this build made, so the gates below
    // run on a fresh checkout, else the one installed for the user.
    juce::File installedDishSoapVst3 (const juce::String& product)
    {
       #if defined (DISHSOAP_DISTORTION_VST3_PATH)
        const juce::String built = product == "Dish Soap Distortion" ? DISHSOAP_DISTORTION_VST3_PATH
                                 : product == "Dish Soap SubSynth"   ? DISHSOAP_SUBSYNTH_VST3_PATH
                                 : product == "Dish Soap Chord"      ? DISHSOAP_CHORD_VST3_PATH
                                                                     : "";
        if (built.isNotEmpty() && juce::File (built).exists())
            return juce::File (built);
       #endif
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
       #if JUCE_MAC
        return home.getChildFile ("Library/Audio/Plug-Ins/VST3/" + product + ".vst3");
       #elif JUCE_WINDOWS
        return juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory)
            .getChildFile ("VST3/" + product + ".vst3");
       #else
        return home.getChildFile (".vst3/" + product + ".vst3");
       #endif
    }

    juce::File installedDistortionVst3()
    {
        return installedDishSoapVst3 ("Dish Soap Distortion");
    }
}

TEST_CASE ("Runtime sandbox eligibility accepts bounded supported plugin layouts")
{
    plugin_sandbox::Eligibility candidate {
        true, plugin_sandbox::Role::audioEffect, false, false, 1, 1, 2, 2, 2, 2
    };
    CHECK (plugin_sandbox::isEligible (candidate));

    SECTION ("preference is opt-in")
    {
        candidate.enabled = false;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("MIDI-effect-only processors are eligible")
    {
        candidate.role = plugin_sandbox::Role::midiEffect;
        candidate.inputBusCount = 0;
        candidate.outputBusCount = 0;
        candidate.inputChannelCount = 0;
        candidate.outputChannelCount = 0;
        candidate.mainInputChannelCount = 0;
        candidate.mainOutputChannelCount = 0;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.outputChannelCount = 2;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("mono and stereo sidechains are eligible")
    {
        candidate.hasSidechain = true;
        candidate.inputBusCount = 2;
        candidate.inputChannelCount = 3;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.inputChannelCount = 4;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.inputChannelCount = 5;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("routed mono and stereo auxiliary outputs are eligible")
    {
        candidate.hasAuxiliaryOutputs = true;
        candidate.outputBusCount = 2;
        candidate.outputChannelCount = 3;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.outputChannelCount = 4;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.hasSidechain = true;
        candidate.inputBusCount = 2;
        candidate.inputChannelCount = 4;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.outputChannelCount = 33;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("disabled optional buses do not prevent isolation")
    {
        candidate.inputBusCount = 2;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.outputBusCount = 2;
        CHECK (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("mono and multichannel layouts remain in process")
    {
        candidate.inputChannelCount = 1;
        candidate.outputChannelCount = 1;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
        candidate.inputChannelCount = 6;
        candidate.outputChannelCount = 6;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
        candidate.hasAuxiliaryOutputs = true;
        candidate.inputChannelCount = 2;
        candidate.outputChannelCount = 3;
        candidate.mainInputChannelCount = 1;
        candidate.mainOutputChannelCount = 1;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
    SECTION ("stereo and multi-output instruments are eligible")
    {
        candidate.role = plugin_sandbox::Role::instrument;
        candidate.inputBusCount = 0;
        candidate.inputChannelCount = 0;
        candidate.outputBusCount = 1;
        candidate.outputChannelCount = 2;
        candidate.mainOutputChannelCount = 2;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.hasAuxiliaryOutputs = true;
        candidate.outputBusCount = 8;
        candidate.outputChannelCount = 16;
        CHECK (plugin_sandbox::isEligible (candidate));
        candidate.outputChannelCount = 33;
        CHECK_FALSE (plugin_sandbox::isEligible (candidate));
    }
}

TEST_CASE ("Runtime sandbox recovery backs off and quarantines repeated failures")
{
    plugin_sandbox::RecoveryState recovery;
    CHECK_FALSE (plugin_sandbox::retryIsDue (recovery, 10000.0));

    CHECK (plugin_sandbox::recordFailure (recovery, 10000.0)
           == plugin_sandbox::RecoveryAction::retryScheduled);
    CHECK (recovery.consecutiveFailures == 1);
    CHECK_FALSE (plugin_sandbox::retryIsDue (recovery, 10999.0));
    CHECK (plugin_sandbox::retryIsDue (recovery, 11000.0));

    CHECK (plugin_sandbox::recordFailure (recovery, 11000.0)
           == plugin_sandbox::RecoveryAction::retryScheduled);
    CHECK_FALSE (plugin_sandbox::retryIsDue (recovery, 14999.0));
    CHECK (plugin_sandbox::retryIsDue (recovery, 15000.0));

    CHECK (plugin_sandbox::recordFailure (recovery, 15000.0)
           == plugin_sandbox::RecoveryAction::quarantined);
    CHECK (recovery.quarantined);
    CHECK_FALSE (plugin_sandbox::retryIsDue (recovery, 999999.0));

    CHECK_FALSE (plugin_sandbox::hasBeenStableLongEnough (20000.0, 49999.0));
    CHECK (plugin_sandbox::hasBeenStableLongEnough (20000.0, 50000.0));
}

TEST_CASE ("Opaque plugin state fingerprint detects byte and length changes")
{
    const std::array<std::uint8_t, 4> first { 1, 2, 3, 4 };
    auto second = first;
    CHECK (plugin_sandbox::fingerprintState (first.data(), first.size())
           == plugin_sandbox::fingerprintState (first.data(), first.size()));
    second[2] = 9;
    CHECK (plugin_sandbox::fingerprintState (first.data(), first.size())
           != plugin_sandbox::fingerprintState (second.data(), second.size()));
    CHECK (plugin_sandbox::fingerprintState (first.data(), first.size())
           != plugin_sandbox::fingerprintState (first.data(), first.size() - 1));
    CHECK (plugin_sandbox::fingerprintState (nullptr, 0)
           == plugin_sandbox::fingerprintState (nullptr, 0));
}

TEST_CASE ("Sandbox launch configuration round-trips plugin description and state")
{
    plugin_sandbox::Configuration source;
    source.description.name = "Configuration Test";
    source.description.descriptiveName = source.description.name;
    source.description.pluginFormatName = "VST3";
    source.description.fileOrIdentifier = "/plugins/configuration-test.vst3";
    source.description.uniqueId = 0x44535743;
    source.sampleRate = 96000.0;
    source.maximumBlockSize = 1024;
    source.busesLayout.inputBuses.add (juce::AudioChannelSet::stereo());
    source.busesLayout.inputBuses.add (juce::AudioChannelSet::mono());
    source.busesLayout.outputBuses.add (juce::AudioChannelSet::stereo());
    source.busesLayout.outputBuses.add (juce::AudioChannelSet::stereo());
    const std::array<std::uint8_t, 6> state { 0, 1, 2, 0, 254, 255 };
    source.state.append (state.data(), state.size());

    plugin_sandbox::Configuration parsed;
    const auto result = plugin_sandbox::parseConfigurationXml (
        plugin_sandbox::makeConfigurationXml (source)->toString(), parsed);
    REQUIRE (result.wasOk());
    CHECK (parsed.description.name == source.description.name);
    CHECK (parsed.description.pluginFormatName == "VST3");
    CHECK (parsed.description.fileOrIdentifier == source.description.fileOrIdentifier);
    CHECK (parsed.sampleRate == Approx (96000.0));
    CHECK (parsed.maximumBlockSize == 1024);
    CHECK_FALSE (parsed.midiEffectOnly);
    REQUIRE (parsed.busesLayout.inputBuses.size() == 2);
    REQUIRE (parsed.busesLayout.outputBuses.size() == 2);
    CHECK (parsed.busesLayout.inputBuses[0] == juce::AudioChannelSet::stereo());
    CHECK (parsed.busesLayout.inputBuses[1] == juce::AudioChannelSet::mono());
    CHECK (parsed.busesLayout.outputBuses[0] == juce::AudioChannelSet::stereo());
    CHECK (parsed.busesLayout.outputBuses[1] == juce::AudioChannelSet::stereo());
    REQUIRE (parsed.state.getSize() == state.size());
    CHECK (std::memcmp (parsed.state.getData(), state.data(), state.size()) == 0);

    auto badProtocol = plugin_sandbox::makeConfigurationXml (source);
    badProtocol->setAttribute ("protocol", 999);
    CHECK (plugin_sandbox::parseConfigurationXml (badProtocol->toString(), parsed).failed());

    auto badRole = plugin_sandbox::makeConfigurationXml (source);
    badRole->setAttribute ("midiEffectOnly", 2);
    CHECK (plugin_sandbox::parseConfigurationXml (badRole->toString(), parsed).failed());

    source.busesLayout = {};
    source.midiEffectOnly = true;
    REQUIRE (plugin_sandbox::parseConfigurationXml (
        plugin_sandbox::makeConfigurationXml (source)->toString(), parsed).wasOk());
    CHECK (parsed.midiEffectOnly);

    source.state.reset();
    CHECK (plugin_sandbox::parseConfigurationXml (
        plugin_sandbox::makeConfigurationXml (source)->toString(), parsed).wasOk());
    CHECK (parsed.state.isEmpty());
}

TEST_CASE ("Sandbox control plane coalesces parameters and snapshots playhead state")
{
    static_assert (std::atomic<double>::is_always_lock_free);
    auto shared = std::make_unique<dsp::PluginSandboxShared>();
    dsp::initialisePluginSandboxShared (*shared);
    shared->parameterCount.store (3, std::memory_order_release);
    CHECK (shared->stateCommandSequence.load() == 0);
    CHECK (shared->workerStateCommandSequence.load() == 0);
    CHECK ((dsp::SandboxStateCommandStatus) shared->stateCommandStatus.load()
           == dsp::SandboxStateCommandStatus::idle);
    CHECK (shared->editorCommandSequence.load() == 0);
    CHECK (shared->workerEditorCommandSequence.load() == 0);
    CHECK ((dsp::SandboxEditorStatus) shared->editorStatus.load()
           == dsp::SandboxEditorStatus::unavailable);
    CHECK (shared->workerEditorStateSequence.load() == 0);
    CHECK (shared->hostEditorStateSequence.load() == 0);
    CHECK (shared->editorStateRequestSequence.load() == 0);
    CHECK (shared->workerEditorStateRequestSequence.load() == 0);
    CHECK (shared->editorStateBytes.load() == 0);
    CHECK ((dsp::SandboxStateCommandStatus) shared->editorStateStatus.load()
           == dsp::SandboxStateCommandStatus::idle);

    dsp::publishSandboxEditorGesture (*shared, 2, true);
    const auto gestureBegin = shared->editorGestureBegin[2].load (
        std::memory_order_acquire);
    CHECK (gestureBegin > 0);
    CHECK (shared->editorGestureEnd[2].load() == 0);
    dsp::publishSandboxEditorGesture (*shared, 2, false);
    CHECK (shared->editorGestureEnd[2].load (std::memory_order_acquire)
           > gestureBegin);

    REQUIRE (dsp::publishSandboxParameterCommand (*shared, 2, 0.25f));
    REQUIRE (dsp::publishSandboxParameterCommand (*shared, 2, 1.5f));
    CHECK_FALSE (dsp::publishSandboxParameterCommand (*shared, 3, 0.5f));
    const auto command = shared->parameterCommands[2].load (std::memory_order_acquire);
    CHECK ((std::uint32_t) (command >> 32) == 2);
    CHECK (dsp::sandboxBitsFloat ((std::uint32_t) command) == Approx (1.0f));
    CHECK ((shared->parameterDirty[0].load() & ((std::uint64_t) 1 << 2)) != 0);

    dsp::publishSandboxParameterValue (*shared, 2, 0.75f);
    const auto mirrored = shared->parameterValues[2].load (std::memory_order_acquire);
    CHECK ((std::uint32_t) (mirrored >> 32) == 1);
    CHECK (dsp::sandboxBitsFloat ((std::uint32_t) mirrored) == Approx (0.75f));

    juce::AudioPlayHead::PositionInfo position;
    position.setTimeInSamples ((juce::int64) 48000);
    position.setTimeInSeconds (1.0);
    position.setBpm (137.5);
    position.setTimeSignature (juce::AudioPlayHead::TimeSignature { 7, 8 });
    position.setPpqPosition (9.25);
    position.setPpqPositionOfLastBarStart (7.0);
    position.setBarCount ((juce::int64) 3);
    position.setLoopPoints (juce::AudioPlayHead::LoopPoints { 4.0, 12.0 });
    position.setIsPlaying (true);
    position.setIsRecording (true);
    position.setIsLooping (true);
    dsp::publishSandboxPlayhead (*shared, position);

    dsp::SandboxPlayheadData copied;
    std::uint64_t sequence = 0;
    REQUIRE (dsp::readSandboxPlayhead (*shared, copied, &sequence));
    CHECK (sequence == 2);
    CHECK (copied.timeInSamples == 48000);
    CHECK (copied.timeInSeconds == Approx (1.0));
    CHECK (copied.bpm == Approx (137.5));
    CHECK (copied.timeSignatureNumerator == 7);
    CHECK (copied.timeSignatureDenominator == 8);
    CHECK (copied.ppqPosition == Approx (9.25));
    CHECK (copied.lastBarPpq == Approx (7.0));
    CHECK (copied.barCount == 3);
    CHECK (copied.loopStartPpq == Approx (4.0));
    CHECK (copied.loopEndPpq == Approx (12.0));
    CHECK ((copied.flags & dsp::sandboxIsPlaying) != 0);
    CHECK ((copied.flags & dsp::sandboxIsRecording) != 0);
    CHECK ((copied.flags & dsp::sandboxIsLooping) != 0);
}

TEST_CASE ("Sandbox pipeline returns wet blocks or delayed dry without blocking")
{
    auto shared = std::make_unique<dsp::PluginSandboxShared>();
    dsp::initialisePluginSandboxShared (*shared);
    dsp::PluginSandboxPipeline pipeline (*shared);
    dsp::PluginSandboxTransport worker (*shared);
    juce::AudioBuffer<float> audio (2, 64);
    juce::MidiBuffer midi;

    fill (audio, 1.0f);
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 9);
    CHECK_FALSE (pipeline.process (audio, midi));
    CHECK (audio.getMagnitude (0, 64) == Approx (0.0f).margin (1.0e-7f));
    CHECK (midi.isEmpty());

    auto* first = worker.claimNext();
    REQUIRE (first != nullptr);
    REQUIRE (first->sequence == 1);
    for (std::uint32_t channel = 0; channel < first->payload.channels; ++channel)
        juce::FloatVectorOperations::multiply (first->payload.audio[(size_t) channel].data(),
                                               2.0f, (int) first->payload.samples);
    worker.complete (*first);

    fill (audio, 3.0f);
    midi.clear();
    midi.addEvent (juce::MidiMessage::noteOn (1, 64, 0.7f), 5);
    CHECK (pipeline.process (audio, midi));
    CHECK (audio.getSample (0, 0) == Approx (2.0f));
    REQUIRE (midi.getNumEvents() == 1);
    CHECK ((*midi.begin()).getMessage().getNoteNumber() == 60);
    CHECK ((*midi.begin()).samplePosition == 9);

    // Sequence 2 starts processing but deliberately misses its deadline. The next callback must
    // return sequence 2's dry input, not current input or stale wet sequence 1.
    auto* late = worker.claimNext();
    REQUIRE (late != nullptr);
    REQUIRE (late->sequence == 2);
    fill (audio, 7.0f);
    midi.clear();
    CHECK_FALSE (pipeline.process (audio, midi));
    CHECK (audio.getSample (0, 0) == Approx (3.0f));
    REQUIRE (midi.getNumEvents() == 1);
    CHECK ((*midi.begin()).getMessage().getNoteNumber() == 64);
    CHECK (pipeline.getFallbackCount() == 1);

    // A late completion is discarded and cannot reappear in a later callback.
    worker.complete (*late);
    CHECK (shared->minimumAcceptedSequence.load() >= 3);
    CHECK (shared->slots[(size_t) (2 % dsp::sandboxSlotCount)].state.load()
           == (std::uint32_t) dsp::SandboxSlotState::empty);
}

TEST_CASE ("Sandbox process fails closed when its packaged worker is missing")
{
    plugin_sandbox::Configuration config;
    config.description.name = "Missing Worker Test";
    config.description.pluginFormatName = "VST3";
    config.description.fileOrIdentifier = "/plugins/missing-worker-test.vst3";
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 256;

    const auto absent = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getNonexistentChildFile ("dishsoap-definitely-missing-worker", {}, false);
    plugin_sandbox::Process sandbox (absent);
    const auto result = sandbox.start (config, 100);
    CHECK (result.failed());
    CHECK (sandbox.getState() == plugin_sandbox::Process::State::failed);
    CHECK (sandbox.getLastError().containsIgnoreCase ("missing"));
    sandbox.stop();
    CHECK (sandbox.getState() == plugin_sandbox::Process::State::stopped);

}

TEST_CASE ("Sandbox process surfaces child configuration failures")
{
    plugin_sandbox::Configuration config;
    config.description.name = "Invalid Configuration Test";
    config.description.pluginFormatName = "VST3";
    config.description.fileOrIdentifier = "/plugins/not-loaded.vst3";
    config.sampleRate = 48000.0;
    config.maximumBlockSize = dsp::sandboxMaxSamples + 1;

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    const auto result = sandbox.start (config, 2000);
    CHECK (result.failed());
    CHECK (sandbox.getState() == plugin_sandbox::Process::State::failed);
    CHECK (sandbox.getLastError().containsIgnoreCase ("block size"));
    CHECK (sandbox.getLastExitCode() == 11);
}

TEST_CASE ("Sandbox transport carries audio and MIDI through shared memory")
{
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getNonexistentChildFile ("dishsoap-sandbox-transport", ".map", false);
    createMapFile (file);
    {
        juce::MemoryMappedFile mapping (file, juce::MemoryMappedFile::readWrite);
        REQUIRE (mapping.getData() != nullptr);
        REQUIRE (mapping.getSize() == sizeof (dsp::PluginSandboxShared));
        auto* shared = ::new (mapping.getData()) dsp::PluginSandboxShared();
        dsp::initialisePluginSandboxShared (*shared);
        dsp::PluginSandboxTransport host (*shared);

        ChildGuard child;
        REQUIRE (child.process.start ({ DISHSOAP_PLUGIN_WORKER_TEST_PATH,
                                        "--transport-self-test", file.getFullPathName() }, 0));
        REQUIRE (waitForStatus (*shared, dsp::SandboxWorkerStatus::ready, 2000));
        auto payload = std::make_unique<dsp::SandboxPayload>();
        juce::AudioBuffer<float> input (2, 32);
        fill (input, 0.25f);
        juce::MidiBuffer inputMidi;
        inputMidi.addEvent (juce::MidiMessage::controllerEvent (2, 74, 99), 11);
        REQUIRE (dsp::encodeSandboxPayload (*payload, input, inputMidi));
        REQUIRE (host.submit (*payload, 1));

        auto returned = std::make_unique<dsp::SandboxPayload>();
        bool ready = false;
        for (int poll = 0; poll < 2000 && ! ready; ++poll)
        {
            ready = host.consume (*returned, 1);
            if (! ready) juce::Thread::sleep (1);
        }
        REQUIRE (ready);
        juce::AudioBuffer<float> output (2, 32);
        juce::MidiBuffer outputMidi;
        dsp::decodeSandboxPayload (*returned, output, outputMidi);
        CHECK (output.getSample (0, 0) == Approx (0.5f));
        CHECK (output.getSample (1, 31) == Approx (0.5f));
        REQUIRE (outputMidi.getNumEvents() == 1);
        CHECK ((*outputMidi.begin()).getMessage().isController());
        CHECK ((*outputMidi.begin()).getMessage().getControllerNumber() == 74);
        CHECK ((*outputMidi.begin()).samplePosition == 11);

        shared->shutdown.store (1, std::memory_order_release);
        REQUIRE (child.process.waitForProcessToFinish (2000));
        CHECK (child.process.getExitCode() == 0);
        shared->~PluginSandboxShared();
    }
    CHECK (file.deleteFile());
}

TEST_CASE ("Plugin worker publishes launch failures through shared memory")
{
    const auto mapFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getNonexistentChildFile ("dishsoap-plugin-worker-failure", ".map", false);
    createMapFile (mapFile);
    {
        juce::MemoryMappedFile mapping (mapFile, juce::MemoryMappedFile::readWrite);
        REQUIRE (mapping.getData() != nullptr);
        auto* shared = ::new (mapping.getData()) dsp::PluginSandboxShared();
        dsp::initialisePluginSandboxShared (*shared);

        ChildGuard child;
        REQUIRE (child.process.start ({ DISHSOAP_PLUGIN_WORKER_TEST_PATH,
                                        "--plugin-worker", mapFile.getFullPathName(),
                                        "--config", mapFile.getSiblingFile ("missing-worker.xml")
                                                             .getFullPathName() }, 0));
        REQUIRE (child.process.waitForProcessToFinish (3000));
        CHECK (child.process.getExitCode() == 10);
        CHECK ((dsp::SandboxWorkerStatus) shared->workerStatus.load (std::memory_order_acquire)
               == dsp::SandboxWorkerStatus::failed);
        CHECK (shared->workerErrorCode.load() == 10);
        CHECK (dsp::readSandboxWorkerError (*shared).containsIgnoreCase ("missing"));
        shared->~PluginSandboxShared();
    }
    CHECK (mapFile.deleteFile());
}

TEST_CASE ("Plugin worker loads and processes a CLAP effect")
{
    const juce::File module (DISHSOAP_TEST_CLAP_PATH);
    REQUIRE (module.existsAsFile());

    plugin_sandbox::Configuration config;
    config.description.name = "Dish Soap Test CLAP Gain";
    config.description.descriptiveName = config.description.name;
    config.description.pluginFormatName = "CLAP";
    config.description.category = "Effect";
    config.description.manufacturerName = "Dish Soap Tests";
    config.description.version = "1.0.0";
    config.description.fileOrIdentifier = module.getFullPathName();
    config.description.uniqueId = juce::String (
        "org.dishsoap.tests.clap-gain").hashCode();
    config.description.deprecatedUid = config.description.uniqueId;
    config.description.numInputChannels = 2;
    config.description.numOutputChannels = 2;
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 64;
    config.busesLayout.inputBuses.add (juce::AudioChannelSet::stereo());
    config.busesLayout.outputBuses.add (juce::AudioChannelSet::stereo());

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    const auto started = sandbox.start (config, 10000);
    INFO (started.getErrorMessage());
    REQUIRE (started.wasOk());
    REQUIRE (sandbox.isReady());
    REQUIRE (sandbox.getParameterCount() == 1);
    REQUIRE (sandbox.getParameterValue (0).has_value());
    CHECK (*sandbox.getParameterValue (0) == Approx (0.5f).margin (1.0e-6f));
    CHECK (sandbox.hasNativeEditor());
    CHECK (sandbox.getNativeEditorStatus() == dsp::SandboxEditorStatus::closed);

    sandbox.setOfflineMode (true);
    REQUIRE (sandbox.prepareOfflinePass (1));
    juce::AudioBuffer<float> audio (2, 64);
    juce::MidiBuffer midi;
    fill (audio, 0.8f);
    REQUIRE (sandbox.processBlock (audio, midi));
    CHECK (audio.getSample (0, 0) == Approx (0.4f).margin (1.0e-6f));
    CHECK (audio.getSample (1, 63) == Approx (0.4f).margin (1.0e-6f));

    REQUIRE (sandbox.setParameterValue (0, 1.0f));
    fill (audio, 0.8f);
    REQUIRE (sandbox.processBlock (audio, midi));
    CHECK (audio.getSample (0, 0) == Approx (0.8f).margin (1.0e-6f));
    CHECK (audio.getSample (1, 63) == Approx (0.8f).margin (1.0e-6f));
    REQUIRE (sandbox.getParameterValue (0).has_value());
    CHECK (*sandbox.getParameterValue (0) == Approx (1.0f).margin (1.0e-6f));

    juce::MemoryBlock state;
    const double restoredGain = 0.25;
    const uint8_t fixedTopology = 0;
    state.append (&restoredGain, sizeof (restoredGain));
    state.append (&fixedTopology, sizeof (fixedTopology));
    REQUIRE (sandbox.setStateInformation (state).wasOk());
    for (int poll = 0; poll < 2000 && sandbox.isStateUpdatePending(); ++poll)
        juce::Thread::sleep (1);
    CHECK_FALSE (sandbox.isStateUpdatePending());
    CHECK_FALSE (sandbox.didLastStateUpdateFail());
    REQUIRE (sandbox.getParameterValue (0).has_value());
    CHECK (*sandbox.getParameterValue (0) == Approx (0.25f).margin (1.0e-6f));
    fill (audio, 0.8f);
    REQUIRE (sandbox.processBlock (audio, midi));
    CHECK (audio.getSample (0, 0) == Approx (0.2f).margin (1.0e-6f));

    juce::MemoryBlock portState;
    const uint8_t expandedPorts = 2;
    portState.append (&restoredGain, sizeof (restoredGain));
    portState.append (&expandedPorts, sizeof (expandedPorts));
    REQUIRE (sandbox.setStateInformation (portState).wasOk());
    for (int poll = 0; poll < 2000
         && (sandbox.isStateUpdatePending()
             || sandbox.getClapHostChangeSequence() == 0); ++poll)
        juce::Thread::sleep (1);
    CHECK_FALSE (sandbox.isStateUpdatePending());
    CHECK (sandbox.getClapHostChangeSequence() > 0);
    CHECK ((sandbox.getClapHostChangeFlags() & ClapHostChangeSource::audioPorts) != 0);
    CHECK ((sandbox.getClapHostChangeFlags() & ClapHostChangeSource::notePorts) != 0);

    sandbox.stop();
    CHECK (sandbox.getState() == plugin_sandbox::Process::State::stopped);

    config.state = portState;
    config.description.numOutputChannels = 4;
    config.busesLayout.outputBuses.add (juce::AudioChannelSet::stereo());
    const auto restarted = sandbox.start (config, 10000);
    INFO (restarted.getErrorMessage());
    REQUIRE (restarted.wasOk());
    CHECK (sandbox.getClapHostChangeSequence() == 0);
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxProducesMidi) == 0);
    sandbox.setOfflineMode (true);
    REQUIRE (sandbox.prepareOfflinePass (2));
    juce::AudioBuffer<float> expandedAudio (4, 64);
    fill (expandedAudio, 0.8f);
    REQUIRE (sandbox.processBlock (expandedAudio, midi));
    CHECK (expandedAudio.getSample (0, 0) == Approx (0.2f).margin (1.0e-6f));

    juce::MemoryBlock expandedParameterState;
    const uint8_t expandedParametersAndPorts = 3;
    expandedParameterState.append (&restoredGain, sizeof (restoredGain));
    expandedParameterState.append (&expandedParametersAndPorts,
                                   sizeof (expandedParametersAndPorts));
    REQUIRE (sandbox.setStateInformation (expandedParameterState).wasOk());
    for (int poll = 0; poll < 2000
         && (sandbox.isStateUpdatePending()
             || sandbox.getClapHostChangeSequence() == 0); ++poll)
        juce::Thread::sleep (1);
    CHECK_FALSE (sandbox.isStateUpdatePending());
    CHECK (sandbox.getClapHostChangeSequence() > 0);
    CHECK ((sandbox.getClapHostChangeFlags()
            & ClapHostChangeSource::parameterTopology) != 0);
    CHECK (sandbox.getParameterCount() == 1);
    sandbox.stop();

    config.state = expandedParameterState;
    const auto parameterRestarted = sandbox.start (config, 10000);
    INFO (parameterRestarted.getErrorMessage());
    REQUIRE (parameterRestarted.wasOk());
    CHECK (sandbox.getClapHostChangeSequence() == 0);
    REQUIRE (sandbox.getParameterCount() == 2);
    REQUIRE (sandbox.getParameterValue (1).has_value());
    sandbox.stop();

    plugin_sandbox::Configuration midi2Config = config;
    midi2Config.description.numOutputChannels = 2;
    midi2Config.busesLayout.outputBuses.remove (1);
    juce::MemoryBlock midi2State;
    const uint8_t midi2Ports = 4;
    midi2State.append (&restoredGain, sizeof (restoredGain));
    midi2State.append (&midi2Ports, sizeof (midi2Ports));
    midi2Config.state = midi2State;
    const auto midi2Started = sandbox.start (midi2Config, 10000);
    INFO (midi2Started.getErrorMessage());
    REQUIRE (midi2Started.wasOk());
    CHECK (sandbox.getClapHostChangeSequence() == 0);
    sandbox.setOfflineMode (true);
    REQUIRE (sandbox.prepareOfflinePass (3));
    juce::AudioBuffer<float> midi2Audio (2, 64);
    fill (midi2Audio, 0.8f);
    midi.clear();
    midi.addEvent (juce::MidiMessage::controllerEvent (4, 74, 96), 11);
    REQUIRE (sandbox.processBlock (midi2Audio, midi));
    const auto midi2ControllerValue = (double) juce::ump::Conversion::scaleTo32 (
        (uint8_t) 96) / (double) std::numeric_limits<uint32_t>::max();
    CHECK (midi2Audio.getSample (0, 0)
           == Approx (0.8 * restoredGain * midi2ControllerValue).margin (1.0e-6));
    REQUIRE (midi.getNumEvents() == 1);
    CHECK ((*midi.begin()).samplePosition == 11);
    CHECK ((*midi.begin()).getMessage().isController());
    CHECK ((*midi.begin()).getMessage().getControllerValue() == 96);
    sandbox.stop();
}

TEST_CASE ("Plugin worker loads and restores a bundled VST3 state")
{
    const auto pluginFile = installedDistortionVst3();
    if (! pluginFile.exists())
    {
        WARN ("Bundled Dish Soap Distortion VST3 is not installed; integration gate skipped");
        return;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);
    juce::AudioPluginFormat* vst3 = nullptr;
    for (auto* format : formats.getFormats())
        if (format->getName() == "VST3") vst3 = format;
    REQUIRE (vst3 != nullptr);

    juce::OwnedArray<juce::PluginDescription> descriptions;
    vst3->findAllTypesForFile (descriptions, pluginFile.getFullPathName());
    REQUIRE (descriptions.size() > 0);

    juce::String loadError;
    auto source = formats.createPluginInstance (*descriptions[0], 48000.0, 512, loadError);
    INFO (loadError);
    REQUIRE (source != nullptr);
    source->setPlayConfigDetails (2, 2, 48000.0, 512);
    source->prepareToPlay (48000.0, 512);
    int mixIndex = -1, levelIndex = -1, driveIndex = -1;
    const auto& sourceParameters = source->getParameters();
    for (int index = 0; index < sourceParameters.size(); ++index)
        if (auto* parameter = sourceParameters[index])
        {
            if (parameter->getName (64) == "Mix")
            {
                parameter->setValueNotifyingHost (0.0f);
                mixIndex = index;
            }
            else if (parameter->getName (64) == "Level")
            {
                parameter->setValueNotifyingHost (0.0f); // -24 dB
                levelIndex = index;
            }
            else if (parameter->getName (64) == "Drive") driveIndex = index;
        }
    REQUIRE (mixIndex >= 0);
    REQUIRE (levelIndex >= 0);
    REQUIRE (driveIndex >= 0);
    const int expectedParameterCount = sourceParameters.size();
    const bool expectedHasEditor = source->hasEditor();

    plugin_sandbox::Configuration config;
    config.description = *descriptions[0];
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 512;
    config.busesLayout = source->getBusesLayout();
    source->getStateInformation (config.state);
    sourceParameters[mixIndex]->setValueNotifyingHost (1.0f);
    sourceParameters[levelIndex]->setValueNotifyingHost (0.5f);
    sourceParameters[driveIndex]->setValueNotifyingHost (0.75f);
    juce::MemoryBlock replacementState;
    source->getStateInformation (replacementState);
    source->releaseResources();
    source.reset();
    REQUIRE (config.state.getSize() > 0);

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    const auto started = sandbox.start (config, 10000);
    INFO (started.getErrorMessage());
    REQUIRE (started.wasOk());
    REQUIRE (sandbox.isReady());
    // A running worker holds one of the few allowances to ask for a realtime
    // thread, and gives it back when it stops (checked at the end).
    CHECK (plugin_sandbox::Process::realtimeAllowancesInUse() == 1);
    CHECK (plugin_sandbox::Process::realtimeAllowanceLimit() >= 1);
    CHECK (sandbox.getLoadedStateBytes() == config.state.getSize());
    CHECK (sandbox.getPluginLatencySamples() > 0);
    CHECK (sandbox.getPipelineLatencySamples() == 512);
    CHECK (sandbox.getTotalLatencySamples()
           == sandbox.getPluginLatencySamples() + 512);
    CHECK (sandbox.getParameterCount() == expectedParameterCount);
    CHECK_FALSE (sandbox.parameterCapacityWasExceeded());
    CHECK (sandbox.hasNativeEditor() == expectedHasEditor);
    CHECK (sandbox.getNativeEditorStatus()
           == (expectedHasEditor ? dsp::SandboxEditorStatus::closed
                                 : dsp::SandboxEditorStatus::unavailable));
    const auto editorSequence = sandbox.getEditorCommandSequence();
    sandbox.closeNativeEditor();
    for (int poll = 0;
         poll < 2000
             && sandbox.getWorkerEditorCommandSequence()
                    != sandbox.getEditorCommandSequence();
         ++poll)
        juce::Thread::sleep (1);
    CHECK (sandbox.getEditorCommandSequence() > editorSequence);
    CHECK (sandbox.getWorkerEditorCommandSequence()
           == sandbox.getEditorCommandSequence());
    juce::MemoryBlock workerStateSnapshot;
    for (int poll = 0;
         poll < 2000 && ! sandbox.consumeNativeEditorState (workerStateSnapshot);
         ++poll)
        juce::Thread::sleep (1);
    CHECK (workerStateSnapshot.getSize() > 0);
    REQUIRE (sandbox.getParameterValue (mixIndex).has_value());
    CHECK (*sandbox.getParameterValue (mixIndex) == Approx (0.0f).margin (1.0e-6f));
    CHECK (*sandbox.getParameterValue (levelIndex) == Approx (0.0f).margin (1.0e-6f));

    juce::AudioBuffer<float> audio (2, 512);
    juce::MidiBuffer midi;
    double finalRms = 0.0;
    juce::AudioPlayHead::PositionInfo position;
    for (int block = 0; block < 6; ++block)
    {
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                audio.setSample (channel, sample,
                    0.2f * std::sin ((float) sample * juce::MathConstants<float>::twoPi / 37.0f));
        position.setTimeInSamples ((juce::int64) block * 512);
        position.setTimeInSeconds ((double) block * 512.0 / 48000.0);
        position.setBpm (143.0);
        position.setTimeSignature (juce::AudioPlayHead::TimeSignature { 5, 4 });
        position.setPpqPosition ((double) block * 512.0 / 48000.0 * 143.0 / 60.0);
        position.setIsPlaying (true);
        sandbox.processBlock (audio, midi, position);
        if (block == 0)
            CHECK (audio.getMagnitude (0, 512) == Approx (0.0f).margin (1.0e-7f));
        juce::Thread::sleep (10); // let this non-realtime test's child finish the submitted block
        finalRms = audio.getRMSLevel (0, 256, 256);
        REQUIRE (std::isfinite (finalRms));
    }
    // Restored Mix=0 / Level=-24 dB should settle far below the 0.141 input RMS.
    CHECK (finalRms > 0.001);
    CHECK (finalRms < 0.03);
    const auto quietRms = finalRms;

    const auto stateSequence = sandbox.getStateCommandSequence();
    REQUIRE (sandbox.setStateInformation (replacementState).wasOk());
    CHECK (sandbox.isStateUpdatePending());
    for (int poll = 0; poll < 2000 && sandbox.isStateUpdatePending(); ++poll)
        juce::Thread::sleep (1);
    CHECK_FALSE (sandbox.isStateUpdatePending());
    CHECK_FALSE (sandbox.didLastStateUpdateFail());
    CHECK (sandbox.getStateCommandSequence() > stateSequence);
    CHECK (sandbox.getWorkerStateCommandSequence() == sandbox.getStateCommandSequence());
    CHECK (sandbox.getLoadedStateBytes() == replacementState.getSize());
    REQUIRE (sandbox.getParameterValue (mixIndex).has_value());
    CHECK (*sandbox.getParameterValue (mixIndex) == Approx (1.0f).margin (1.0e-6f));
    CHECK (*sandbox.getParameterValue (levelIndex) == Approx (0.5f).margin (1.0e-6f));
    CHECK (*sandbox.getParameterValue (driveIndex) == Approx (0.75f).margin (1.0e-6f));

    const auto levelRevision = sandbox.getParameterRevision (levelIndex);
    REQUIRE (sandbox.setParameterValue (levelIndex, 0.25f));
    REQUIRE (sandbox.setParameterValue (levelIndex, 1.0f)); // coalesced: only this reaches the worker
    REQUIRE (sandbox.setParameterValue (mixIndex, 1.0f));
    REQUIRE (sandbox.setParameterValue (driveIndex, 1.0f));
    for (int block = 6; block < 14; ++block)
    {
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                audio.setSample (channel, sample,
                    0.2f * std::sin ((float) sample * juce::MathConstants<float>::twoPi / 37.0f));
        position.setTimeInSamples ((juce::int64) block * 512);
        position.setTimeInSeconds ((double) block * 512.0 / 48000.0);
        position.setPpqPosition ((double) block * 512.0 / 48000.0 * 143.0 / 60.0);
        sandbox.processBlock (audio, midi, position);
        juce::Thread::sleep (10);
        finalRms = audio.getRMSLevel (0, 256, 256);
    }
    CHECK (finalRms > quietRms * 5.0);
    REQUIRE (sandbox.getParameterValue (levelIndex).has_value());
    CHECK (*sandbox.getParameterValue (levelIndex) == Approx (1.0f).margin (1.0e-6f));
    CHECK (*sandbox.getParameterValue (mixIndex) == Approx (1.0f).margin (1.0e-6f));
    CHECK (*sandbox.getParameterValue (driveIndex) == Approx (1.0f).margin (1.0e-6f));
    CHECK (sandbox.getParameterRevision (levelIndex) > levelRevision);
    CHECK (sandbox.getWorkerHeartbeat() >= 5);
    CHECK (sandbox.getFallbackCount() == 0);
    CHECK (sandbox.getWorkerPlayheadSequence() > 0);
    CHECK (sandbox.poll() == plugin_sandbox::Process::State::ready);

    sandbox.setOfflineMode (true);
    CHECK (sandbox.isOfflineMode());
    CHECK (sandbox.getLatencySamples() == sandbox.getPluginLatencySamples());
    REQUIRE (sandbox.prepareOfflinePass (1001));
    const auto offlineHeartbeat = sandbox.getWorkerHeartbeat();
    fill (audio, 0.2f);
    midi.clear();
    position.setTimeInSamples (8192);
    REQUIRE (sandbox.processBlock (audio, midi, position));
    CHECK (sandbox.getWorkerHeartbeat() > offlineHeartbeat);
    CHECK (audio.getMagnitude (0, 0, audio.getNumSamples()) > 0.001f);
    CHECK (sandbox.getFallbackCount() == 0);
    REQUIRE (sandbox.prepareOfflinePass (1002));
    sandbox.stop();
    CHECK (plugin_sandbox::Process::realtimeAllowancesInUse() == 0);
    CHECK (sandbox.getState() == plugin_sandbox::Process::State::stopped);
}

TEST_CASE ("Plugin worker renders a bundled instrument from MIDI")
{
    const auto pluginFile = installedDishSoapVst3 ("Dish Soap SubSynth");
    if (! pluginFile.exists())
    {
        WARN ("Bundled Dish Soap SubSynth VST3 is not installed; instrument gate skipped");
        return;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);
    juce::AudioPluginFormat* vst3 = nullptr;
    for (auto* format : formats.getFormats())
        if (format->getName() == "VST3") vst3 = format;
    REQUIRE (vst3 != nullptr);

    juce::OwnedArray<juce::PluginDescription> descriptions;
    vst3->findAllTypesForFile (descriptions, pluginFile.getFullPathName());
    REQUIRE (descriptions.size() > 0);
    REQUIRE (descriptions[0]->isInstrument);

    juce::String error;
    auto source = formats.createPluginInstance (*descriptions[0], 48000.0, 512, error);
    INFO (error);
    REQUIRE (source != nullptr);
    source->setPlayConfigDetails (0, 2, 48000.0, 512);
    source->prepareToPlay (48000.0, 512);

    plugin_sandbox::Configuration config;
    config.description = *descriptions[0];
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 512;
    config.busesLayout = source->getBusesLayout();
    source->getStateInformation (config.state);
    source->releaseResources();
    source.reset();

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    const auto started = sandbox.start (config, 10000);
    INFO (started.getErrorMessage());
    REQUIRE (started.wasOk());
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxIsInstrument) != 0);
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxAcceptsMidi) != 0);

    juce::AudioBuffer<float> audio (2, 512);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    for (int block = 0; block < 12; ++block)
    {
        audio.clear();
        midi.clear();
        if (block == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        if (block == 8)
            midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        sandbox.processBlock (audio, midi);
        juce::Thread::sleep (10);
        peak = juce::jmax (peak,
            juce::jmax (audio.getMagnitude (0, 0, audio.getNumSamples()),
                        audio.getMagnitude (1, 0, audio.getNumSamples())));
    }
    CHECK (peak > 0.001f);
    CHECK (sandbox.getWorkerHeartbeat() >= 8);
    sandbox.stop();
}

TEST_CASE ("Plugin worker transforms MIDI without touching track audio")
{
    const auto pluginFile = installedDishSoapVst3 ("Dish Soap Chord");
    if (! pluginFile.exists())
    {
        WARN ("Bundled Dish Soap Chord VST3 is not installed; MIDI-effect gate skipped");
        return;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);
    juce::AudioPluginFormat* vst3 = nullptr;
    for (auto* format : formats.getFormats())
        if (format->getName() == "VST3") vst3 = format;
    REQUIRE (vst3 != nullptr);

    juce::OwnedArray<juce::PluginDescription> descriptions;
    vst3->findAllTypesForFile (descriptions, pluginFile.getFullPathName());
    REQUIRE (descriptions.size() > 0);

    juce::String error;
    auto source = formats.createPluginInstance (*descriptions[0], 48000.0, 512, error);
    INFO (error);
    REQUIRE (source != nullptr);
    source->setPlayConfigDetails (0, 0, 48000.0, 512);
    source->prepareToPlay (48000.0, 512);

    plugin_sandbox::Configuration config;
    config.description = *descriptions[0];
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 512;
    config.midiEffectOnly = true;
    config.busesLayout = source->getBusesLayout();
    source->getStateInformation (config.state);
    source->releaseResources();
    source.reset();

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    const auto started = sandbox.start (config, 10000);
    INFO (started.getErrorMessage());
    REQUIRE (started.wasOk());
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxIsMidiEffect) != 0);
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxAcceptsMidi) != 0);
    CHECK ((sandbox.getPluginFlags() & dsp::sandboxProducesMidi) != 0);

    juce::AudioBuffer<float> audio (2, 512);
    juce::MidiBuffer midi;
    fill (audio, 0.25f);
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 37);
    sandbox.processBlock (audio, midi);
    juce::Thread::sleep (20);

    fill (audio, 0.5f);
    midi.clear();
    sandbox.processBlock (audio, midi);

    CHECK (audio.getSample (0, 0) == Approx (0.25f).margin (1.0e-6f));
    CHECK (audio.getSample (1, 511) == Approx (0.25f).margin (1.0e-6f));
    CHECK (midi.getNumEvents() > 0);
    CHECK (sandbox.getWorkerHeartbeat() >= 1);
    sandbox.stop();
}

TEST_CASE ("Sandbox transport abandon and complete never leak ring slots under contention")
{
    auto shared = std::make_unique<dsp::PluginSandboxShared>();
    dsp::initialisePluginSandboxShared (*shared);
    dsp::PluginSandboxTransport host (*shared);
    dsp::PluginSandboxTransport worker (*shared);

    std::atomic<bool> stop { false };
    std::thread workerThread ([&]
    {
        while (! stop.load (std::memory_order_acquire))
        {
            if (auto* slot = worker.claimNext())
                worker.complete (*slot);
            else
                std::this_thread::yield();
        }
        while (auto* slot = worker.claimNext())
            worker.complete (*slot);
    });

    auto payload = std::make_unique<dsp::SandboxPayload>();
    payload->channels = 2;
    payload->samples = 32;
    for (std::uint64_t seq = 1; seq <= 2000; ++seq)
    {
        while (! host.submit (*payload, seq))
        {
            if (seq > 1) host.abandon (seq - 1);
            std::this_thread::yield();
        }
        if ((seq & 1u) == 0)
            host.abandon (seq);
        else
        {
            auto out = std::make_unique<dsp::SandboxPayload>();
            if (! host.consume (*out, seq))
                host.abandon (seq);
        }
    }
    host.abandon (2000);
    stop.store (true, std::memory_order_release);
    workerThread.join();

    // Every slot must be empty (zero leaked slots).
    for (const auto& slot : shared->slots)
        CHECK (slot.state.load (std::memory_order_acquire)
               == (std::uint32_t) dsp::SandboxSlotState::empty);
}

TEST_CASE ("Sandbox process drains in-flight realtime slot when switching to offline mode")
{
    const juce::File module (DISHSOAP_TEST_CLAP_PATH);
    REQUIRE (module.existsAsFile());

    plugin_sandbox::Configuration config;
    config.description.name = "Dish Soap Test CLAP Gain";
    config.description.descriptiveName = config.description.name;
    config.description.pluginFormatName = "CLAP";
    config.description.category = "Effect";
    config.description.manufacturerName = "Dish Soap Tests";
    config.description.version = "1.0.0";
    config.description.fileOrIdentifier = module.getFullPathName();
    config.description.uniqueId = juce::String ("org.dishsoap.tests.clap-gain").hashCode();
    config.description.deprecatedUid = config.description.uniqueId;
    config.description.numInputChannels = 2;
    config.description.numOutputChannels = 2;
    config.sampleRate = 48000.0;
    config.maximumBlockSize = 64;
    config.busesLayout.inputBuses.add (juce::AudioChannelSet::stereo());
    config.busesLayout.outputBuses.add (juce::AudioChannelSet::stereo());

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    REQUIRE (sandbox.start (config, 10000).wasOk());

    // Submit a realtime block leaving its response unconsumed in-flight, then switch to offline.
    juce::AudioBuffer<float> audio (2, 64);
    juce::MidiBuffer midi;
    fill (audio, 0.8f);
    (void) sandbox.processBlock (audio, midi);

    sandbox.setOfflineMode (true);
    REQUIRE (sandbox.prepareOfflinePass (1));
    for (int block = 0; block < 10; ++block)
    {
        fill (audio, 0.8f);
        midi.clear();
        REQUIRE (sandbox.processBlock (audio, midi));
        CHECK (audio.getSample (0, 0) == Approx (0.4f).margin (1.0e-6f));
    }
    sandbox.stop();
}
