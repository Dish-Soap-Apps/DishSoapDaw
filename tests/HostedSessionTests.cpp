#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "engine/PlaybackEngine.h"
#include "io/OfflineRender.h"
#include "model/Routing.h"
#include "model/ProjectModel.h"
#include "hosting/PluginChangeWatchers.h"
#include "hosting/PluginHost.h"
#include "hosting/PluginScanIsolation.h"
#include "effects/eq/Eq.h"
#include "effects/compressor/Compressor.h"
#include "effects/limiter/Limiter.h"
#include <cmath>
#include <iostream>

using namespace dishsoap;

#if JUCE_MAC
namespace
{
    struct ProcessorBank
    {
        std::vector<std::shared_ptr<juce::AudioProcessor>> processors;
        ~ProcessorBank()
        {
            for (auto& processor : processors)
                processor->releaseResources();
        }
    };

    void setNativeParameter (juce::AudioProcessor& processor, const juce::String& id, float value)
    {
        for (auto* parameter : processor.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
                ranged != nullptr && ranged->paramID == id)
            {
                ranged->setValueNotifyingHost (ranged->convertTo0to1 (value));
                return;
            }
        FAIL ("Missing native parameter: " + id.toStdString());
    }

    int setHostedParameter (juce::AudioProcessor& processor, const juce::String& name, float normalized)
    {
        for (int index = 0; index < processor.getParameters().size(); ++index)
            if (processor.getParameters()[index]->getName (128) == name)
            {
                processor.getParameters()[index]->setValueNotifyingHost (normalized);
                return index;
            }
        FAIL ("Missing hosted parameter: " + name.toStdString());
        return -1;
    }

    std::shared_ptr<juce::AudioPluginInstance> loadPlugin (juce::AudioPluginFormat& format,
                                                          const juce::String& identifier,
                                                          double rate, int block)
    {
        INFO (identifier.toStdString());
        juce::OwnedArray<juce::PluginDescription> descriptions;
        format.findAllTypesForFile (descriptions, identifier);
        REQUIRE (descriptions.size() == 1);
        juce::String error;
        auto instance = format.createInstanceFromDescription (*descriptions[0], rate, block, error);
        INFO (error.toStdString());
        REQUIRE (instance != nullptr);
        return std::shared_ptr<juce::AudioPluginInstance> (std::move (instance));
    }

    std::shared_ptr<LoadedSample> makePercussion (double rate, double contentSeconds)
    {
        auto sample = std::make_shared<LoadedSample>();
        sample->sampleRate = rate;
        sample->lengthSeconds = contentSeconds;
        sample->buffer.setSize (2, (int) std::ceil (rate * contentSeconds));
        juce::Random noise (0x445357);
        for (int i = 0; i < sample->buffer.getNumSamples(); ++i)
        {
            const double time = (double) i / rate;
            const double beat = std::fmod (time, 0.5);
            const double hat = std::fmod (time, 0.25);
            const auto kick = 0.40 * std::sin (juce::MathConstants<double>::twoPi
                                              * (48.0 * beat + 2.5 * (1.0 - std::exp (-beat * 35.0))))
                                  * std::exp (-beat * 20.0);
            const auto tick = 0.06 * (noise.nextDouble() * 2.0 - 1.0) * std::exp (-hat * 110.0);
            sample->buffer.setSample (0, i, (float) (kick + tick));
            sample->buffer.setSample (1, i, (float) (kick - tick * 0.65));
        }
        return sample;
    }

    struct Session
    {
        // Engine snapshots must release references before the bank tears down DSP.
        ProcessorBank bank;
        std::unique_ptr<EngineState> state = std::make_unique<EngineState>();
        juce::ValueTree saved { "HostedSessionProcessorState" };
    };

    std::unique_ptr<Session> makeSession (double rate, int block, double contentSeconds,
                                         bool activeStrip, const juce::ValueTree& restore = {},
                                         bool omitNativeStrip = false)
    {
        auto session = std::make_unique<Session>();
        session->saved.setProperty ("fixtureVersion", 1, nullptr);
        juce::AudioUnitPluginFormat au;
        juce::VST3PluginFormat vst;
        auto eq = loadPlugin (vst, DISHSOAP_SESSION_EQ_PATH, rate, block);
        auto synth = loadPlugin (vst, DISHSOAP_SESSION_SYNTH_PATH, rate, block);
        auto delay = loadPlugin (au, "AudioUnit:Effects/aufx,dely,appl", rate, block);
        setHostedParameter (*synth, "Oscillator 1", 2.0f / 3.0f);
        setHostedParameter (*synth, "Noise", 0.0f);
        setHostedParameter (*delay, "Delay Time", 0.125f);
        setHostedParameter (*delay, "Feedback", 0.25f);
        setHostedParameter (*delay, "Dry/Wet Mix", 1.0f);

        auto add = [&] (std::vector<PluginSlot>& chain, std::shared_ptr<juce::AudioProcessor> processor,
                       const juce::String& id, PluginStage stage, bool bypassed)
        {
            const auto old = restore.getChildWithProperty ("id", id);
            if (restore.isValid())
            {
                REQUIRE (old.isValid());
                juce::MemoryBlock state;
                REQUIRE (state.fromBase64Encoding (old["blob"].toString()));
                REQUIRE_FALSE (state.isEmpty());
                // Avoid a false positive from restoring onto identical defaults.
                REQUIRE_FALSE (processor->getParameters().isEmpty());
                auto* changed = processor->getParameters().getFirst();
                changed->setValueNotifyingHost (changed->getValue() < 0.5f ? 1.0f : 0.0f);
                processor->setStateInformation (state.getData(), (int) state.getSize());
                const auto values = old.getChildWithName ("Parameters");
                REQUIRE (values.getNumChildren() == processor->getParameters().size());
                float maximumParameterError = 0.0f;
                for (int index = 0; index < values.getNumChildren(); ++index)
                    maximumParameterError = juce::jmax (maximumParameterError,
                        std::abs (processor->getParameters()[index]->getValue()
                                  - (float) values.getChild (index)["value"]));
                CHECK (maximumParameterError <= 1.0e-6f);
            }
            const bool instrument = stage == PluginStage::instrument;
            processor->setPlayConfigDetails (instrument ? 0 : 2, 2, rate, block);
            processor->prepareToPlay (rate, block);
            juce::MemoryBlock blob;
            processor->getStateInformation (blob);
            REQUIRE_FALSE (blob.isEmpty());
            juce::ValueTree saved ("Processor"), values ("Parameters");
            saved.setProperty ("id", id, nullptr);
            saved.setProperty ("name", processor->getName(), nullptr);
            saved.setProperty ("blob", blob.toBase64Encoding(), nullptr);
            if (auto* plugin = dynamic_cast<juce::AudioPluginInstance*> (processor.get()))
                saved.setProperty ("description", plugin->getPluginDescription().createXml()->toString(), nullptr);
            for (auto* parameter : processor->getParameters())
            {
                juce::ValueTree value ("Parameter");
                value.setProperty ("value", parameter->getValue(), nullptr);
                values.appendChild (value, nullptr);
            }
            saved.appendChild (values, nullptr);
            session->saved.appendChild (saved, nullptr);
            PluginSlot slot;
            slot.instance = processor;
            slot.stage = stage;
            slot.bypassed = bypassed;
            chain.push_back (std::move (slot));
            session->bank.processors.push_back (std::move (processor));
        };
        auto strip = [&] (std::vector<PluginSlot>& chain, const juce::String& owner, bool master)
        {
            if (omitNativeStrip)
                return;
            auto nativeEq = std::make_shared<EqProcessor>();
            setNativeParameter (*nativeEq, "b0_gain", 3.0f);
            add (chain, nativeEq, owner + "-eq", PluginStage::audiofx, ! activeStrip);
            auto compressor = std::make_shared<CompressorProcessor>();
            setNativeParameter (*compressor, "threshold", -24.0f);
            setNativeParameter (*compressor, "ratio", 2.0f);
            setNativeParameter (*compressor, "makeup", 0.0f);
            add (chain, compressor, owner + "-compressor", PluginStage::audiofx, ! activeStrip);
            if (master)
            {
                auto limiter = std::make_shared<LimiterProcessor>();
                setNativeParameter (*limiter, "ceiling", -1.0f);
                add (chain, limiter, owner + "-limiter", PluginStage::audiofx, ! activeStrip);
            }
        };

        session->state->tracks.resize (3);
        auto& audio = session->state->tracks[0];
        auto& midi = session->state->tracks[1];
        auto& sendReturn = session->state->tracks[2];
        ClipVoice clip;
        clip.sample = makePercussion (rate, contentSeconds);
        clip.lengthSeconds = contentSeconds;
        clip.fadeOutSeconds = 0.02;
        audio.clips.push_back (std::move (clip));
        add (audio.plugins, eq, "hosted-eq", PluginStage::audiofx, false);
        audio.pan = -0.15f;
        midi.isMidi = true;
        midi.gainDb = -6.0f;
        midi.pan = 0.15f;
        constexpr int notes[] { 36, 43, 39, 46 };
        for (int i = 0; (double) i * 0.5 < contentSeconds; ++i)
        {
            NoteEvent note;
            note.startSeconds = (double) i * 0.5;
            note.lengthSeconds = 0.35;
            note.note = notes[i % 4];
            note.velocity = 0.65f;
            midi.notes.push_back (note);
        }
        add (midi.plugins, synth, "hosted-synth", PluginStage::instrument, false);
        add (sendReturn.plugins, delay, "hosted-delay", PluginStage::audiofx, false);
        SendTap send;
        send.destIndex = 2;
        send.levelDb = -14.0f;
        audio.sends.push_back (send);
        midi.sends.push_back (send);
        strip (session->state->masterPlugins, "master", true);

        const auto order = routing::computeRenderOrder ({ -1, -1, -1 }, { { 0, 2 }, { 1, 2 } });
        REQUIRE_FALSE (order.brokeCycle);
        session->state->renderOrder = order.order;
        session->state->renderLevels = order.levels;
        // The wet return retains its intentional delay; do not align away that
        // effect when accounting for the source-path plug-in latency.
        int sourceLatency = 0;
        for (const auto& slot : audio.plugins)
            if (! slot.bypassed) sourceLatency += slot.getLatencySamples();
        session->state->masterOutputLatencySamples = sourceLatency;
        for (const auto& slot : session->state->masterPlugins)
            if (! slot.bypassed) session->state->masterOutputLatencySamples += slot.getLatencySamples();
        return session;
    }

    juce::AudioBuffer<float> render (Session& session, double rate, int block, double seconds, bool offline)
    {
        PlaybackEngine engine;
        engine.setMulticoreRenderingEnabled (false);
        engine.setMasterGainDb (0.0f);
        engine.prepare (rate, block);
        engine.setState (std::move (session.state));
        if (offline)
            return renderProject (engine, rate, block, seconds, false);
        const int samples = (int) (rate * seconds);
        juce::AudioBuffer<float> result (2, samples);
        engine.play();
        for (int offset = 0; offset < samples; offset += block)
        {
            const int count = juce::jmin (block, samples - offset);
            juce::AudioBuffer<float> view (result.getArrayOfWritePointers(), 2, offset, count);
            engine.process (view);
        }
        engine.stop();
        return result;
    }

    float maximumDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        REQUIRE (a.getNumChannels() == b.getNumChannels());
        REQUIRE (a.getNumSamples() == b.getNumSamples());
        float difference = 0.0f;
        bool finite = true;
        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int sample = 0; sample < a.getNumSamples(); ++sample)
            {
                const float x = a.getSample (channel, sample), y = b.getSample (channel, sample);
                finite = finite && std::isfinite (x) && std::isfinite (y);
                difference = juce::jmax (difference, std::abs (x - y));
            }
        REQUIRE (finite);
        return difference;
    }

    void writeAndReadBack (const juce::File& file, const juce::AudioBuffer<float>& buffer, double rate)
    {
        REQUIRE (writeWav (buffer, rate, file, 24, 0));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        REQUIRE (reader->lengthInSamples == buffer.getNumSamples());
        REQUIRE (reader->numChannels == 2);
        CHECK (reader->bitsPerSample == 24);
        CHECK (reader->sampleRate == Catch::Approx (rate));
        juce::AudioBuffer<float> decoded (2, buffer.getNumSamples());
        REQUIRE (reader->read (&decoded, 0, decoded.getNumSamples(), 0, true, true));
        CHECK (maximumDifference (buffer, decoded) <= 2.0f / 8388608.0f);
    }

    void writeProjectFixture (const juce::File& directory, const juce::ValueTree& processors,
                               double rate, double content, bool activeStrip)
    {
        ProjectModel project;
        project.setBpm (120.0);
        project.setMasterGainDb (0.0f);
        const juce::String name = activeStrip ? "Mixed Active" : "Mixed Bypassed";
        project.state.setProperty (ids::name, name, nullptr);
        auto audio = project.tracks().getChild (0);
        project.setTrackName (audio, "Percussion");
        auto midi = project.addMidiTrack ("SubSynth Bass");
        auto sendReturn = project.addReturnTrack ("AU Delay Return");
        project.setTrackPan (audio, -0.15f);
        project.setTrackPan (midi, 0.15f);
        project.setTrackGainDb (midi, -6.0f);
        const auto folder = directory.getChildFile (name);
        const auto percussion = folder.getChildFile ("Audio/percussion.wav");
        REQUIRE (writeWav (makePercussion (rate, content)->buffer, rate, percussion, 24, 0));
        auto audioClip = project.addClip (audio, project.addAudioSource (percussion), 0.0, content, "Percussion");
        audioClip.setProperty (ids::fadeOut, 0.02, nullptr);
        const auto midiId = project.addMidiSource();
        const auto midiSource = project.getSourceById (midiId);
        constexpr int notes[] { 36, 43, 39, 46 };
        for (int i = 0; (double) i * 0.5 < content; ++i)
            project.addNote (midiSource, notes[i % 4], (double) i * 0.5, 0.35, 0.65f);
        project.addClip (midi, midiId, 0.0, content, "Bass pattern");
        for (auto track : { audio, midi })
            project.setSendLevelDb (project.addSend (track, sendReturn[ids::id].toString()), -14.0f);
        auto addHosted = [&] (juce::ValueTree owner, const char* key, const char* slot)
        {
            const auto saved = processors.getChildWithProperty ("id", key);
            REQUIRE (saved.isValid());
            REQUIRE (saved["description"].toString().isNotEmpty());
            REQUIRE (project.addPlugin (owner, saved["description"], saved["name"], slot, saved["blob"]).isValid());
        };
        addHosted (audio, "hosted-eq", pluginslot::audiofx);
        addHosted (midi, "hosted-synth", pluginslot::instrument);
        addHosted (sendReturn, "hosted-delay", pluginslot::audiofx);
        auto setMasterStrip = [&] (const juce::String& prefix)
        {
            for (auto module : { ProjectModel::NativeModule::eq, ProjectModel::NativeModule::compressor,
                                 ProjectModel::NativeModule::limiter })
            {
                const auto suffix = module == ProjectModel::NativeModule::eq ? "-eq"
                                  : module == ProjectModel::NativeModule::compressor ? "-compressor" : "-limiter";
                const auto saved = processors.getChildWithProperty ("id", prefix + suffix);
                REQUIRE (saved.isValid());
                project.setPluginStateBlob (
                    ProjectModel::getNativeModule (project.master(), module), saved["blob"]);
                project.setNativeModuleEnabled (project.master(), module, activeStrip);
            }
        };
        setMasterStrip ("master");
        const auto file = folder.getChildFile (name + ".dishsoap");
        REQUIRE (project.saveTo (file));
        ProjectModel restored;
        REQUIRE (restored.loadFrom (file));
        REQUIRE (restored.missingAudioFiles().isEmpty());
        REQUIRE (restored.tracks().getNumChildren() == 3);
        CHECK (ProjectModel::getNotes (restored.getSourceById (midiId)).getNumChildren() == 16);
        for (int index = 0; index < 3; ++index)
        {
            const auto track = restored.tracks().getChild (index);
            CHECK (ProjectModel::getPlugins (track).getNumChildren() == 1);
            CHECK_FALSE (ProjectModel::getNativeStrip (track).isValid());
        }
        CHECK (ProjectModel::getNativeModuleEnabled (restored.master(), ProjectModel::NativeModule::limiter) == activeStrip);
    }
}

TEST_CASE ("Deferred AUDelay load notifications do not dirty restored state",
           "[.][hosted-dirty-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::AudioUnitPluginFormat au;
    auto delay = loadPlugin (au, "AudioUnit:Effects/aufx,dely,appl", 48000.0, 512);
    delay->setPlayConfigDetails (2, 2, 48000.0, 512);
    delay->prepareToPlay (48000.0, 512);
    setHostedParameter (*delay, "Delay Time", 0.125f);
    juce::MemoryBlock saved;
    delay->getStateInformation (saved);
    REQUIRE_FALSE (saved.isEmpty());
    delay->setStateInformation (saved.getData(), (int) saved.getSize());
    struct NotificationProbe : juce::AudioProcessorListener
    {
        explicit NotificationProbe (juce::AudioProcessor& p) : processor (p) { processor.addListener (this); }
        ~NotificationProbe() override { processor.removeListener (this); }
        juce::AudioProcessor& processor;
        std::atomic<int> programChanges { 0 };
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
        {
            if (details.programChanged) ++programChanges;
        }
    } probe (*delay);
    {
        PluginStateWatcher watcher (*delay);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        CHECK (probe.programChanges.load() > 0); // actual AU delivery, not a synthetic notification
        CHECK_FALSE (watcher.hasStateChange());
        const auto index = setHostedParameter (*delay, "Delay Time", 0.25f);
        PluginParamWatcher parameterWatcher ("delay", index, *delay->getParameters()[index]);
        delay->getParameters()[index]->setValueNotifyingHost (0.375f);
        CHECK (parameterWatcher.touchedSincePoll.exchange (false));
        delay->updateHostDisplay (juce::AudioProcessorListener::ChangeDetails()
                                     .withNonParameterStateChanged (true));
        CHECK (watcher.hasStateChange());
        watcher.captureBaseline();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
        CHECK_FALSE (watcher.hasStateChange());
    }
    delay->releaseResources();
}

TEST_CASE ("Mixed hosted session preserves render and restored-state parity", "[.][hosted-session]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto outputPath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_OUTPUT_DIR", {});
    REQUIRE (juce::File::isAbsolutePath (outputPath));
    const juce::File output (outputPath);
    REQUIRE (output.createDirectory().wasOk());
    juce::String report = "# Mixed hosted-session evidence\n\nListening status: NOT REVIEWED. No audio device was opened.\n\n";
    struct Configuration { double rate; int block; double content; };
    for (const auto configuration : { Configuration { 44100.0, 64, 2.0 },
                                      Configuration { 48000.0, 257, 2.0 },
                                      Configuration { 96000.0, 1024, 2.0 },
                                      Configuration { 48000.0, 256, 8.0 } })
    {
        const auto [rate, block, content] = configuration;
        CAPTURE (rate, block);
        for (const bool activeStrip : { false, true })
        {
            CAPTURE (activeStrip);
            const auto label = juce::String ((int) rate) + "-" + juce::String (block)
                             + (activeStrip ? "-active" : "-bypassed");
            auto liveSession = makeSession (rate, block, content, activeStrip);
            const auto stateFile = output.getChildFile (label + "-processors.xml");
            REQUIRE (liveSession->saved.createXml()->writeTo (stateFile));
            const auto xml = juce::XmlDocument::parse (stateFile);
            REQUIRE (xml != nullptr);
            const auto restoredState = juce::ValueTree::fromXml (*xml);
            REQUIRE (restoredState.isValid());
            const auto live = render (*liveSession, rate, block, content + 2.0, false);
            auto offlineSession = makeSession (rate, block, content, activeStrip);
            const auto offline = render (*offlineSession, rate, block, content + 2.0, true);
            auto restoredSession = makeSession (rate, block, content, activeStrip, restoredState);
            const auto restored = render (*restoredSession, rate, block, content + 2.0, true);
            const float renderError = maximumDifference (live, offline);
            const float restoreError = maximumDifference (offline, restored);
            CAPTURE (renderError, restoreError);
            CHECK (renderError <= 1.0e-6f);
            CHECK (restoreError <= 1.0e-6f);
            if (! activeStrip)
            {
                auto noStripSession = makeSession (rate, block, content, false, {}, true);
                const auto noStrip = render (*noStripSession, rate, block, content + 2.0, true);
                CHECK (maximumDifference (offline, noStrip) <= 0.0f);
            }
            const auto peak = offline.getMagnitude (0, offline.getNumSamples());
            CHECK (peak > 0.01f);
            CHECK (peak < 1.0f);
            if (activeStrip) CHECK (peak <= juce::Decibels::decibelsToGain (-1.0f) + 1.0e-5f);
            report += "- " + label + ": playback/export max error " + juce::String (renderError, 9)
                    + ", restored-state max error " + juce::String (restoreError, 9)
                    + ", sample peak " + juce::String (juce::Decibels::gainToDecibels (peak), 2) + " dBFS.\n";
            if (content > 7.0)
            {
                writeProjectFixture (output, liveSession->saved, rate, content, activeStrip);
                auto audioOnlySession = makeSession (rate, block, content, activeStrip);
                audioOnlySession->state->tracks[1].audible = false;
                const auto audioOnly = render (*audioOnlySession, rate, block, content + 2.0, true);
                auto midiOnlySession = makeSession (rate, block, content, activeStrip);
                midiOnlySession->state->tracks[0].audible = false;
                const auto midiOnly = render (*midiOnlySession, rate, block, content + 2.0, true);
                CHECK (audioOnly.getMagnitude (0, audioOnly.getNumSamples()) > 0.01f);
                CHECK (midiOnly.getMagnitude (0, midiOnly.getNumSamples()) > 0.01f);
                CHECK (maximumDifference (offline, audioOnly) > 0.01f);
                CHECK (maximumDifference (offline, midiOnly) > 0.01f);
                writeAndReadBack (output.getChildFile (activeStrip ? "02-native-strip-active.wav" : "01-native-strip-bypassed.wav"), offline, rate);
                writeAndReadBack (output.getChildFile (activeStrip ? "04-active-restored.wav" : "03-bypassed-restored.wav"), restored, rate);
            }
            std::cout << label << ": render=" << renderError << " restore=" << restoreError << std::endl;
        }
    }
    report += "\nWAVs: 48 kHz / 24-bit stereo, eight seconds of content plus two seconds of tail.\n"
              "Native-strip bypass is the reference; the active mix intentionally changes tone/dynamics.\n"
              "The XML files are processor-state fixtures, not full Dish Soap project documents.\n"
              "This gate uses the real render/export path but does not certify hardware playback, GUI session restore, or listening quality.\n";
    REQUIRE (output.getChildFile ("RESULTS.md").replaceWithText (report));
}
#endif

namespace
{
    juce::File isolatedSettingsDirectory()
    {
        const auto settingsPath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_SETTINGS_DIR", {});
        REQUIRE ((settingsPath.isEmpty() || juce::File::isAbsolutePath (settingsPath)));
        const auto settingsRoot = settingsPath.isEmpty()
            ? juce::File::getSpecialLocation (juce::File::tempDirectory) : juce::File (settingsPath);
        // Every run receives a fresh folder, including direct Catch2 invocations
        // outside the CMake smoke target. Preserve it for inspection after failure.
        const auto directory = settingsRoot.getChildFile (
            "dishsoap-hosted-" + juce::Uuid().toString());
        REQUIRE (directory.createDirectory().wasOk());
        return directory;
    }

    std::shared_ptr<juce::AudioPluginInstance> loadPreparedVst3 (
        PluginHost& host, const juce::String& path, double rate, int block)
    {
        // Non-Apple build-tree paths climb out of Contents/<architecture>.
        // JUCE's format extension check uses the raw path before normalizing
        // it, so resolve the traversal before asking the real host to scan it.
        const juce::File bundle (path);
        const auto identifier = bundle.getFullPathName();
        INFO (identifier.toStdString());
        REQUIRE (bundle.isDirectory());
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> descriptions;
        format.findAllTypesForFile (descriptions, identifier);
        REQUIRE (descriptions.size() == 1);
        // Use the app's real bus configuration and prepare path; preparing the
        // fixture manually would hide a host-instantiation regression.
        auto instance = host.createInstance (*descriptions[0], rate, block);
        REQUIRE (instance != nullptr);
        return std::shared_ptr<juce::AudioPluginInstance> (std::move (instance));
    }

    void selectNormalizedParameter (juce::AudioProcessor& processor,
                                    const juce::String& name, float value)
    {
        for (auto* parameter : processor.getParameters())
            if (parameter->getName (128) == name)
            {
                parameter->setValueNotifyingHost (value);
                return;
            }
        FAIL ("Missing hosted parameter: " + name.toStdString());
    }

    struct SustainedProcessors
    {
        std::vector<std::shared_ptr<juce::AudioProcessor>> processors;
        ~SustainedProcessors()
        {
            for (auto& processor : processors)
                processor->releaseResources();
        }
    };
}

TEST_CASE ("Hosted instrument stays audible throughout a held note",
           "[.][hosted-sustain]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto settingsDirectory = isolatedSettingsDirectory();
    AppSettings settings (settingsDirectory);
    REQUIRE (settings.getPluginScanDeadMansPedalFile().getParentDirectory() == settingsDirectory);
    PluginHost host (settings);
    struct Configuration { double rate; int block; };
    juce::String report = "# Sustained hosted instrument evidence\n\n"
        "Eight-second held notes through PluginHost and PlaybackEngine. "
        "No audio device was opened; hardware timing and listening remain unverified.\n\n";
    for (const auto configuration : { Configuration { 44100.0, 64 },
                                      Configuration { 48000.0, 257 },
                                      Configuration { 48000.0, 512 },
                                      Configuration { 96000.0, 1024 } })
    {
        const auto [rate, block] = configuration;
        for (const bool liveMidi : { false, true })
            for (const bool withEffect : { false, true })
            {
                CAPTURE (rate, block, liveMidi, withEffect);
                // Declare the bank before the engine so engine snapshots release
                // their processors before releaseResources tears down their DSP.
                SustainedProcessors bank;
                auto synth = loadPreparedVst3 (host, DISHSOAP_SESSION_SYNTH_PATH, rate, block);
                bank.processors.push_back (synth);
                // A stable sine patch makes every held block audibly nonzero;
                // random noise or a decaying preset could conceal a dropout.
                selectNormalizedParameter (*synth, "Oscillator 1", 1.0f);
                selectNormalizedParameter (*synth, "Oscillator Mix", 0.0f);
                selectNormalizedParameter (*synth, "Noise", 0.0f);
                selectNormalizedParameter (*synth, "Filter Envelope Amount", 0.0f);
                selectNormalizedParameter (*synth, "Resonance", 0.0f);
                selectNormalizedParameter (*synth, "Sustain", 1.0f);
                selectNormalizedParameter (*synth, "Release", 0.0f);
                selectNormalizedParameter (*synth, "Level", 0.15f);

                auto state = std::make_unique<EngineState>();
                state->tracks.resize (1);
                auto& track = state->tracks[0];
                track.isMidi = true;
                PluginSlot instrument;
                instrument.instance = synth;
                instrument.stage = PluginStage::instrument;
                track.plugins.push_back (std::move (instrument));
                if (withEffect)
                {
                    auto eq = loadPreparedVst3 (host, DISHSOAP_SESSION_EQ_PATH, rate, block);
                    bank.processors.push_back (eq);
                    PluginSlot effect;
                    effect.instance = std::move (eq);
                    effect.stage = PluginStage::audiofx;
                    track.plugins.push_back (std::move (effect));
                }
                constexpr double holdSeconds = 8.0;
                if (! liveMidi)
                {
                    NoteEvent note;
                    note.note = 69;
                    note.velocity = 0.8f;
                    note.lengthSeconds = holdSeconds;
                    track.notes.push_back (note);
                }
                state->renderOrder = { 0 };
                state->renderLevels = { { 0 } };

                PlaybackEngine engine;
                engine.setMasterGainDb (0.0f);
                engine.prepare (rate, block);
                engine.setState (std::move (state));
                if (liveMidi)
                {
                    engine.setLiveTargetTrack (0);
                    engine.pushLiveEvent (69, 0.8f, true);
                }
                else
                    engine.play();

                juce::AudioBuffer<float> output (2, block);
                float minimumHeldPeak = 1.0f;
                float lateTailPeak = 0.0f;
                bool finite = true;
                int checkedBlocks = 0;
                const int heldSamples = (int) (holdSeconds * rate);
                const int totalSamples = heldSamples + (int) rate;
                bool sentLiveOff = false;
                for (int offset = 0; offset < totalSamples; offset += block)
                {
                    if (liveMidi && offset >= heldSamples && ! sentLiveOff)
                    {
                        engine.pushLiveEvent (69, 0.0f, false);
                        sentLiveOff = true;
                    }
                    engine.process (output);
                    for (int channel = 0; channel < output.getNumChannels(); ++channel)
                        for (int sample = 0; sample < output.getNumSamples(); ++sample)
                            finite = finite && std::isfinite (output.getSample (channel, sample));
                    const float peak = output.getMagnitude (0, output.getNumSamples());
                    // Allow the attack and note-off blocks; all intervening
                    // callbacks must contain the held voice, including the
                    // odd 257-frame size that shifts note/block boundaries.
                    if (offset >= (int) (0.1 * rate) && offset + block <= heldSamples)
                    {
                        minimumHeldPeak = juce::jmin (minimumHeldPeak, peak);
                        ++checkedBlocks;
                    }
                    if (offset >= heldSamples + (int) (0.5 * rate))
                        lateTailPeak = juce::jmax (lateTailPeak, peak);
                }
                engine.stop();
                REQUIRE (checkedBlocks > 100);
                CHECK (finite);
                CAPTURE (minimumHeldPeak, lateTailPeak);
                CHECK (minimumHeldPeak > 0.001f);
                CHECK (lateTailPeak < 0.0001f);
                CHECK_FALSE (engine.hadLiveOverflow());
                report += "- " + juce::String ((int) rate) + " Hz / " + juce::String (block)
                    + " frames / " + (liveMidi ? "live MIDI" : "arrangement")
                    + (withEffect ? " / SubSynth + EQ" : " / SubSynth")
                    + ": " + juce::String (checkedBlocks) + " held blocks, minimum peak "
                    + juce::String (minimumHeldPeak, 6) + ", late tail peak "
                    + juce::String (lateTailPeak, 6) + ".\n";
            }
    }
    const auto outputPath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_OUTPUT_DIR", {});
    if (outputPath.isNotEmpty())
    {
        REQUIRE (juce::File::isAbsolutePath (outputPath));
        const juce::File output (outputPath);
        REQUIRE (output.createDirectory().wasOk());
        REQUIRE (output.getChildFile ("SUSTAINED-RESULTS.md").replaceWithText (report));
    }
}

TEST_CASE ("Complete staged bundled suite scans and loads every instrument",
           "[.][hosted-bundled-suite]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto bundlePath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_BUNDLE_DIR", {});
    const auto scannerPath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_SCANNER_PATH", {});
    REQUIRE (juce::File::isAbsolutePath (bundlePath));
    REQUIRE (juce::File::isAbsolutePath (scannerPath));
    const juce::File bundles (bundlePath), scanner (scannerPath);
    REQUIRE (bundles.isDirectory());
    REQUIRE (scanner.existsAsFile());
    const auto inventory = juce::XmlDocument::parse (juce::File (DISHSOAP_SESSION_INVENTORY_PATH));
    REQUIRE (inventory != nullptr);
    REQUIRE (inventory->hasTagName ("DishSoapBundledSuiteInventory"));
    REQUIRE (inventory->getNumChildElements() > 0);
    const auto stagedBundles = bundles.findChildFiles (juce::File::findDirectories, false, "*.vst3");
    REQUIRE (stagedBundles.size() == inventory->getNumChildElements());

    const auto settingsDirectory = isolatedSettingsDirectory();
    AppSettings settings (settingsDirectory);
    REQUIRE (settings.dataFolder() == settingsDirectory);
    PluginHost host (settings);
    constexpr double rate = 48000.0;
    constexpr int block = 256;
    int scanned = 0, instrumentCount = 0;
    juce::XmlElement discovered ("KNOWNPLUGINS");
    juce::String report = "# Staged bundled suite evidence\n\n"
        "The staged scanner probes every expected bundle; every instrument is "
        "loaded and prepared by PluginHost and processes note-on/note-off buffers. "
        "No audio device or plugin editor is opened.\n\n";
    for (const auto* entry : inventory->getChildIterator())
    {
        REQUIRE (entry->hasTagName ("Bundle"));
        const auto product = entry->getStringAttribute ("product");
        const bool isInstrument = entry->getBoolAttribute ("instrument");
        CAPTURE (product, isInstrument);
        const auto bundle = bundles.getChildFile (product + ".vst3");
        REQUIRE (bundle.isDirectory());
        const auto identifier = bundle.getFullPathName();
        const auto probe = plugin_scan::runHelper (scanner, "VST3", identifier, 30000);
        INFO (probe.error.toStdString());
        REQUIRE (probe.succeeded());
        juce::OwnedArray<juce::PluginDescription> descriptions;
        const auto parsed = plugin_scan::parseResponse (
            probe.responseXml, "VST3", identifier, descriptions);
        INFO (parsed.getErrorMessage().toStdString());
        REQUIRE (parsed.wasOk());
        REQUIRE (descriptions.size() == 1);
        const auto& description = *descriptions[0];
        REQUIRE (description.isInstrument == isInstrument);
        REQUIRE (description.manufacturerName == "Dish Soap");
        discovered.addChildElement (description.createXml().release());
        ++scanned;
        if (isInstrument)
        {
            ++instrumentCount;
            SustainedProcessors bank;
            auto instance = host.createInstance (description, rate, block);
            REQUIRE (instance != nullptr);
            bank.processors.emplace_back (std::move (instance));
            auto& processor = *bank.processors.back();
            CHECK (processor.acceptsMidi());
            CHECK (processor.getSampleRate() == Catch::Approx (rate));
            CHECK (processor.getBlockSize() == block);
            REQUIRE (processor.getTotalNumOutputChannels() == 2);
            const int channels = juce::jmax (2, processor.getTotalNumInputChannels());
            juce::AudioBuffer<float> audio (channels, block);
            juce::MidiBuffer midi;
            for (int index = 0; index < 4; ++index)
            {
                audio.clear();
                midi.clear();
                if (index == 0)
                    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 96), 7);
                if (index == 3)
                    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 31);
                processor.processBlock (audio, midi);
                bool finite = true;
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
                        finite = finite && std::isfinite (audio.getSample (channel, sample));
                REQUIRE (finite);
            }
        }
        report += "- " + product + (isInstrument ? ": scanned, instrument load/prepare/DSP passed.\n"
                                                  : ": scanned as effect.\n");
        std::cout << product << (isInstrument ? ": instrument load passed" : ": effect scan passed")
                  << std::endl;
    }
    CHECK (scanned == inventory->getNumChildElements());
    REQUIRE (instrumentCount > 0);
    report += "\n" + juce::String (scanned) + " bundles scanned; "
        + juce::String (instrumentCount) + " instruments loaded.\n"
        "This check covers inventory, discovery, loading and finite DSP; "
        "it does not certify hardware callback deadlines, GUI menus or listening.\n";
    const auto outputPath = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_SESSION_OUTPUT_DIR", {});
    if (outputPath.isNotEmpty())
    {
        REQUIRE (juce::File::isAbsolutePath (outputPath));
        const juce::File output (outputPath);
        REQUIRE (output.createDirectory().wasOk());
        REQUIRE (output.getChildFile ("BUNDLED-SUITE-RESULTS.md").replaceWithText (report));
        REQUIRE (discovered.writeTo (output.getChildFile ("BUNDLED-SUITE-PLUGINS.xml")));
    }
}
