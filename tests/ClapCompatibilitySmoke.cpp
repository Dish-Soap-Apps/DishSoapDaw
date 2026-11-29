#include "hosting/ClapPluginFormat.h"
#include "hosting/PluginSandboxProcess.h"
#include "hosting/PluginScanIsolation.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace dishsoap;

namespace
{
    struct Options
    {
        juce::StringArray modules;
        int editorMilliseconds = 0;
    };

    void print (const juce::String& message)
    {
        std::cout << message << std::endl;
    }

    Options parseOptions (int argc, char** argv)
    {
        Options result;
        for (int index = 1; index < argc; ++index)
        {
            const juce::String argument (argv[index]);
            if (argument == "--plugin" && index + 1 < argc)
                result.modules.add (juce::String (argv[++index]));
            else if (argument == "--editor-ms" && index + 1 < argc)
                result.editorMilliseconds = juce::jlimit (
                    0, 600000, juce::String (argv[++index]).getIntValue());
            else if (argument == "--help")
            {
                print ("Usage: ClapCompatibilitySmoke [--plugin <module.clap>]... "
                       "[--editor-ms <milliseconds>]");
                std::exit (0);
            }
            else
            {
                print ("Unknown or incomplete option: " + argument);
                std::exit (2);
            }
        }
        if (result.modules.isEmpty())
            result.modules.add (DISHSOAP_TEST_CLAP_PATH);
        return result;
    }

    int totalChannels (const juce::Array<juce::AudioChannelSet>& buses)
    {
        int result = 0;
        for (const auto& bus : buses)
            result += bus.size();
        return result;
    }

    bool bufferIsFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
                if (! std::isfinite (buffer.getSample (channel, sample)))
                    return false;
        return true;
    }

    void fillInputs (juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), 0.05f,
                                               buffer.getNumSamples());
    }

    bool waitForEditorStatus (plugin_sandbox::Process& sandbox,
                              dsp::SandboxEditorStatus wanted, int timeoutMilliseconds)
    {
        const auto started = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - started
               < (double) timeoutMilliseconds)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
            if (sandbox.poll() != plugin_sandbox::Process::State::ready)
                return false;
            if (sandbox.getNativeEditorStatus() == wanted)
                return true;
        }
        return sandbox.getNativeEditorStatus() == wanted;
    }

    bool exerciseDescription (const juce::PluginDescription& description,
                              int editorMilliseconds)
    {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        print ("  plugin: " + description.name + " [" + description.manufacturerName + "]");

        ClapPluginFormat format;
        juce::String error;
        auto instance = format.createInstanceFromDescription (
            description, sampleRate, blockSize, error);
        if (instance == nullptr)
        {
            print ("    FAIL direct load: " + error);
            return false;
        }

        const auto layout = instance->getBusesLayout();
        const auto inputChannels = totalChannels (layout.inputBuses);
        const auto outputChannels = totalChannels (layout.outputBuses);
        const auto bufferChannels = juce::jmax (2, inputChannels, outputChannels);
        if (inputChannels > dsp::sandboxMaxChannels
            || outputChannels > dsp::sandboxMaxChannels)
        {
            print ("    FAIL layout exceeds the 32-channel worker contract");
            return false;
        }

        juce::MemoryBlock state;
        instance->getStateInformation (state);
        plugin_sandbox::Configuration config;
        config.description = description;
        config.state = state;
        config.busesLayout = layout;
        config.sampleRate = sampleRate;
        config.maximumBlockSize = blockSize;
        config.midiEffectOnly = instance->isMidiEffect()
            && inputChannels == 0 && outputChannels == 0;

        instance->prepareToPlay (sampleRate, blockSize);
        juce::AudioBuffer<float> directAudio (bufferChannels, blockSize);
        juce::MidiBuffer directMidi;
        for (int block = 0; block < 4; ++block)
        {
            fillInputs (directAudio);
            directMidi.clear();
            if (instance->acceptsMidi())
            {
                if (block == 0)
                    directMidi.addEvent (juce::MidiMessage::noteOn (
                        1, 60, (juce::uint8) 96), 7);
                if (block == 3)
                    directMidi.addEvent (juce::MidiMessage::noteOff (1, 60), 31);
            }
            instance->processBlock (directAudio, directMidi);
            if (! bufferIsFinite (directAudio))
            {
                print ("    FAIL direct DSP produced a non-finite sample");
                instance->releaseResources();
                return false;
            }
        }
        if (! state.isEmpty())
            instance->setStateInformation (state.getData(), (int) state.getSize());
        instance->releaseResources();
        instance.reset();
        print ("    PASS direct load/state/DSP");

        plugin_sandbox::Process sandbox (
            juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
        const auto started = sandbox.start (config, 30000);
        if (started.failed())
        {
            print ("    FAIL isolated worker: " + started.getErrorMessage());
            return false;
        }

        sandbox.setOfflineMode (true);
        if (! sandbox.prepareOfflinePass (1))
        {
            print ("    FAIL isolated worker could not prepare an exact pass");
            sandbox.stop();
            return false;
        }
        juce::AudioBuffer<float> workerAudio (bufferChannels, blockSize);
        juce::MidiBuffer workerMidi;
        for (int block = 0; block < 4; ++block)
        {
            fillInputs (workerAudio);
            workerMidi.clear();
            if (sandbox.acceptsMidi())
            {
                if (block == 0)
                    workerMidi.addEvent (juce::MidiMessage::noteOn (
                        1, 60, (juce::uint8) 96), 7);
                if (block == 3)
                    workerMidi.addEvent (juce::MidiMessage::noteOff (1, 60), 31);
            }
            if (! sandbox.processBlock (workerAudio, workerMidi)
                || ! bufferIsFinite (workerAudio))
            {
                print ("    FAIL isolated DSP or worker liveness");
                sandbox.stop();
                return false;
            }
        }
        print ("    PASS isolated worker/state/DSP");

        if (editorMilliseconds > 0)
        {
            sandbox.setOfflineMode (false);
            if (! sandbox.hasNativeEditor())
            {
                print ("    INFO no native editor advertised; generic controls remain available");
            }
            else if (! sandbox.openNativeEditor()
                     || ! waitForEditorStatus (sandbox, dsp::SandboxEditorStatus::open, 5000))
            {
                print ("    FAIL isolated native editor did not open");
                sandbox.stop();
                return false;
            }
            else
            {
                print ("    CHECK editor visually for scaling, input, resize and close behavior");
                const auto shownAt = juce::Time::getMillisecondCounterHiRes();
                while (juce::Time::getMillisecondCounterHiRes() - shownAt
                       < (double) editorMilliseconds)
                {
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
                    if (sandbox.poll() != plugin_sandbox::Process::State::ready)
                    {
                        print ("    FAIL worker exited while its editor was open");
                        sandbox.stop();
                        return false;
                    }
                }
                sandbox.closeNativeEditor();
                if (! waitForEditorStatus (sandbox, dsp::SandboxEditorStatus::closed, 5000))
                {
                    print ("    FAIL isolated native editor did not close cleanly");
                    sandbox.stop();
                    return false;
                }
                print ("    PASS isolated native editor lifecycle");
            }
        }

        sandbox.stop();
        return true;
    }

    bool exerciseModule (const juce::String& modulePath, int editorMilliseconds)
    {
        const juce::File module (modulePath);
        print ("module: " + module.getFullPathName());
        if (! module.exists())
        {
            print ("  FAIL module does not exist");
            return false;
        }

        const auto probe = plugin_scan::runHelper (
            juce::File (DISHSOAP_SCANNER_TEST_PATH), "CLAP",
            module.getFullPathName(), 30000);
        if (! probe.succeeded())
        {
            print ("  FAIL isolated scan: " + probe.error);
            return false;
        }

        juce::OwnedArray<juce::PluginDescription> descriptions;
        const auto parsed = plugin_scan::parseResponse (
            probe.responseXml, "CLAP", module.getFullPathName(), descriptions);
        if (parsed.failed() || descriptions.isEmpty())
        {
            print ("  FAIL scanner metadata: "
                   + (parsed.failed() ? parsed.getErrorMessage() : "no descriptors"));
            return false;
        }
        print ("  PASS isolated scan (" + juce::String (descriptions.size())
               + " descriptor(s))");

        bool success = true;
        for (const auto* description : descriptions)
            if (description != nullptr)
                success = exerciseDescription (*description, editorMilliseconds) && success;
        return success;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    const auto options = parseOptions (argc, argv);
    bool success = true;
    for (const auto& module : options.modules)
        success = exerciseModule (module, options.editorMilliseconds) && success;
    print (success ? "CLAP compatibility smoke: PASS"
                   : "CLAP compatibility smoke: FAIL");
    return success ? 0 : 1;
}
