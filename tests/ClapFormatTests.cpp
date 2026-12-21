#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "hosting/ClapPluginFormat.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <atomic>
#include <limits>
#include <thread>

using namespace juce;
using namespace dishsoap;

namespace
{
    class TestPlayHead final : public AudioPlayHead
    {
    public:
        Optional<PositionInfo> getPosition() const override
        {
            PositionInfo position;
            position.setBpm (137.0);
            position.setPpqPosition (12.5);
            position.setTimeInSeconds (4.25);
            position.setTimeSignature (TimeSignature { 7, 8 });
            position.setLoopPoints (LoopPoints { 8.0, 16.0 });
            position.setPpqPositionOfLastBarStart (12.0);
            position.setBarCount (3);
            position.setIsPlaying (true);
            position.setIsRecording (true);
            position.setIsLooping (true);
            return position;
        }
    };
}

TEST_CASE ("CLAP adapter discovers, instantiates, processes and restores state")
{
    ScopedJuceInitialiser_GUI juce;
    const File module (DISHSOAP_TEST_CLAP_PATH);
    REQUIRE (module.existsAsFile());

    ClapPluginFormat format;
    REQUIRE (format.fileMightContainThisPluginType (module.getFullPathName()));

    OwnedArray<PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, module.getFullPathName());
    REQUIRE (descriptions.size() == 1);
    CHECK (descriptions[0]->name == "Dish Soap Test CLAP Gain");
    CHECK (descriptions[0]->pluginFormatName == "CLAP");
    CHECK_FALSE (descriptions[0]->isInstrument);

    String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], 48000.0, 64, error);
    INFO (error);
    REQUIRE (instance != nullptr);
    REQUIRE (instance->getParameters().size() == 1);
    instance->prepareToPlay (48000.0, 64);

    AudioBuffer<float> audio (2, 64);
    MidiBuffer midi;
    REQUIRE (instance->hasEditor());
    std::unique_ptr<AudioProcessorEditor> nativeEditor (
        instance->createEditorAndMakeActive());
    REQUIRE (nativeEditor != nullptr);
    CHECK (nativeEditor->getWidth() == 480);
    CHECK (nativeEditor->getHeight() == 240);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.0625f));

    auto guiControlState = [] (uint8_t command)
    {
        MemoryBlock result;
        const double gain = 0.5;
        result.append (&gain, sizeof (gain));
        result.append (&command, sizeof (command));
        return result;
    };
    auto hideGui = guiControlState (0x40);
    instance->setStateInformation (hideGui.getData(), (int) hideGui.getSize());
    MessageManager::getInstance()->runDispatchLoopUntil (10);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.5f));

    auto resizeGui = guiControlState (0x08);
    instance->setStateInformation (resizeGui.getData(), (int) resizeGui.getSize());
    MessageManager::getInstance()->runDispatchLoopUntil (10);
    CHECK (nativeEditor->getWidth() == 640);
    CHECK (nativeEditor->getHeight() == 320);

    auto showGui = guiControlState (0x20);
    instance->setStateInformation (showGui.getData(), (int) showGui.getSize());
    MessageManager::getInstance()->runDispatchLoopUntil (10);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.0625f));

    auto closeGui = guiControlState (0x10);
    instance->setStateInformation (closeGui.getData(), (int) closeGui.getSize());
    MessageManager::getInstance()->runDispatchLoopUntil (10);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.5f));
    nativeEditor.reset();

    midi.addEvent (MidiMessage::controllerEvent (3, 74, 64), 5);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.5f * 64.0f / 127.0f));
    REQUIRE (midi.getNumEvents() == 1);
    const auto expressionMessage = (*midi.begin()).getMessage();
    CHECK (expressionMessage.isController());
    CHECK (expressionMessage.getChannel() == 3);
    CHECK (expressionMessage.getControllerNumber() == 74);
    CHECK (expressionMessage.getControllerValue() == 64);
    midi.clear();

    auto* clapChanges = dynamic_cast<ClapHostChangeSource*> (instance.get());
    REQUIRE (clapChanges != nullptr);

    auto midi2Ports = guiControlState (0x04);
    instance->setStateInformation (midi2Ports.getData(), (int) midi2Ports.getSize());
    for (int poll = 0; poll < 100; ++poll)
    {
        MessageManager::getInstance()->runDispatchLoopUntil (5);
        const auto changes = clapChanges->consumeClapHostChanges();
        if ((changes & ClapHostChangeSource::notePorts) != 0)
            break;
        if (poll == 99)
            FAIL ("MIDI 2.0 note-port dialect change was not published");
    }
    instance->prepareToPlay (48000.0, 64);
    clapChanges->resumeAfterClapHostChanges();

    midi.addEvent (MidiMessage::controllerEvent (4, 74, 96), 11);
    midi.addEvent (MidiMessage::noteOn (4, 61, (uint8_t) 100), 17);
    midi.addEvent (MidiMessage::pitchWheel (4, 10000), 23);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    const auto midi2ControllerValue = (double) ump::Conversion::scaleTo32 ((uint8_t) 96)
        / (double) std::numeric_limits<uint32_t>::max();
    CHECK (audio.getSample (0, 0)
           == Catch::Approx (0.5 * midi2ControllerValue).margin (1.0e-6));
    REQUIRE (midi.getNumEvents() == 3);
    auto midi2Event = midi.begin();
    CHECK ((*midi2Event).samplePosition == 11);
    CHECK ((*midi2Event).getMessage().isController());
    CHECK ((*midi2Event).getMessage().getChannel() == 4);
    CHECK ((*midi2Event).getMessage().getControllerNumber() == 74);
    CHECK ((*midi2Event).getMessage().getControllerValue() == 96);
    ++midi2Event;
    CHECK ((*midi2Event).samplePosition == 17);
    CHECK ((*midi2Event).getMessage().isNoteOn());
    CHECK ((*midi2Event).getMessage().getNoteNumber() == 61);
    CHECK ((*midi2Event).getMessage().getVelocity() == 100);
    ++midi2Event;
    CHECK ((*midi2Event).samplePosition == 23);
    CHECK ((*midi2Event).getMessage().isPitchWheel());
    CHECK ((*midi2Event).getMessage().getPitchWheelValue() == 10000);
    midi.clear();

    auto expandedPorts = guiControlState (0x02);
    instance->setStateInformation (expandedPorts.getData(), (int) expandedPorts.getSize());
    for (int poll = 0; poll < 100 && instance->getBusCount (false) != 2; ++poll)
        MessageManager::getInstance()->runDispatchLoopUntil (5);
    REQUIRE (instance->getBusCount (false) == 2);
    CHECK (instance->getTotalNumOutputChannels() == 4);
    CHECK_FALSE (instance->producesMidi());
    const auto expandedPortChanges = clapChanges->consumeClapHostChanges();
    CHECK ((expandedPortChanges & ClapHostChangeSource::audioPorts) != 0);
    CHECK ((expandedPortChanges & ClapHostChangeSource::notePorts) != 0);
    instance->prepareToPlay (48000.0, 64);
    clapChanges->resumeAfterClapHostChanges();

    auto collapsedPorts = guiControlState (0x00);
    instance->setStateInformation (collapsedPorts.getData(), (int) collapsedPorts.getSize());
    for (int poll = 0; poll < 100 && instance->getBusCount (false) != 1; ++poll)
        MessageManager::getInstance()->runDispatchLoopUntil (5);
    REQUIRE (instance->getBusCount (false) == 1);
    CHECK (instance->getTotalNumOutputChannels() == 2);
    CHECK (instance->producesMidi());
    CHECK (clapChanges->consumeClapHostChanges() != 0);
    instance->prepareToPlay (48000.0, 64);
    clapChanges->resumeAfterClapHostChanges();

    audio.clear();
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f, audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.5f));
    CHECK (audio.getSample (1, 63) == Catch::Approx (0.5f));

    auto* gain = instance->getParameters()[0];
    gain->setValue (1.0f);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f, audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (1.0f));

    TestPlayHead playHead;
    instance->setPlayHead (&playHead);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.25f));
    CHECK (audio.getSample (1, 63) == Catch::Approx (0.25f));
    instance->setPlayHead (nullptr);

    midi.addEvent (MidiMessage::programChange (2, 11), 7);
    const uint8_t sysex[] { 0xf0, 0x7d, 0x44, 0x01, 0xf7 };
    midi.addEvent (sysex, (int) std::size (sysex), 19);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    REQUIRE (midi.getNumEvents() == 2);
    auto event = midi.begin();
    CHECK ((*event).samplePosition == 7);
    CHECK ((*event).getMessage().isProgramChange());
    CHECK ((*event).getMessage().getRawDataSize() == 2);
    ++event;
    CHECK ((*event).samplePosition == 19);
    CHECK ((*event).getMessage().isSysEx());
    CHECK ((*event).getMessage().getRawDataSize() == (int) std::size (sysex));
    CHECK (std::memcmp ((*event).getMessage().getRawData(), sysex, std::size (sysex)) == 0);
    midi.clear();

    MemoryBlock state;
    instance->getStateInformation (state);
    REQUIRE (state.getSize() == sizeof (double) + sizeof (uint8_t));

    gain->setValue (0.25f);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f, audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.25f));

    instance->setStateInformation (state.getData(), (int) state.getSize());
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f, audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (1.0f));

    auto flushState = state;
    static_cast<uint8_t*> (flushState.getData())[sizeof (double)] = 0x80;
    instance->setStateInformation (flushState.getData(), (int) flushState.getSize());
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        FloatVectorOperations::fill (audio.getWritePointer (channel), 1.0f,
                                     audio.getNumSamples());
    instance->processBlock (audio, midi);
    CHECK (audio.getSample (0, 0) == Catch::Approx (0.5f));

    std::atomic<bool> render { true };
    std::atomic<int> renderedBlocks { 0 };
    std::thread renderThread ([&]
    {
        AudioBuffer<float> liveAudio (2, 64);
        MidiBuffer liveMidi;
        while (render.load (std::memory_order_acquire))
        {
            for (int channel = 0; channel < liveAudio.getNumChannels(); ++channel)
                FloatVectorOperations::fill (liveAudio.getWritePointer (channel), 1.0f,
                                             liveAudio.getNumSamples());
            instance->processBlock (liveAudio, liveMidi);
            renderedBlocks.fetch_add (1, std::memory_order_relaxed);
        }
    });

    auto expandedState = state;
    static_cast<uint8_t*> (expandedState.getData())[sizeof (double)] = 1;
    instance->setStateInformation (expandedState.getData(), (int) expandedState.getSize());
    for (int poll = 0; poll < 100 && instance->getParameters().size() != 2; ++poll)
        MessageManager::getInstance()->runDispatchLoopUntil (5);
    const auto expandedParameterCount = instance->getParameters().size();
    const auto expandedParameterName = expandedParameterCount > 1
        ? instance->getParameters()[1]->getName (64) : String();
    const auto expandedLatency = instance->getLatencySamples();
    const auto expandedTail = instance->getTailLengthSeconds();
    CHECK ((clapChanges->consumeClapHostChanges()
            & ClapHostChangeSource::parameterTopology) != 0);
    instance->prepareToPlay (48000.0, 64);
    clapChanges->resumeAfterClapHostChanges();

    instance->setStateInformation (state.getData(), (int) state.getSize());
    for (int poll = 0; poll < 100 && instance->getParameters().size() != 1; ++poll)
        MessageManager::getInstance()->runDispatchLoopUntil (5);
    const auto collapsedParameterCount = instance->getParameters().size();
    const auto collapsedLatency = instance->getLatencySamples();
    const auto collapsedTail = instance->getTailLengthSeconds();
    CHECK ((clapChanges->consumeClapHostChanges()
            & ClapHostChangeSource::parameterTopology) != 0);
    instance->prepareToPlay (48000.0, 64);
    clapChanges->resumeAfterClapHostChanges();
    render.store (false, std::memory_order_release);
    renderThread.join();

    REQUIRE (expandedParameterCount == 2);
    CHECK (expandedParameterName == "Tone");
    CHECK (expandedLatency == 128);
    CHECK (expandedTail == Catch::Approx (1.0));
    REQUIRE (collapsedParameterCount == 1);
    CHECK (collapsedLatency == 0);
    CHECK (collapsedTail == Catch::Approx (0.0));
    CHECK (renderedBlocks.load (std::memory_order_relaxed) > 0);
}

TEST_CASE ("CLAP default paths include the platform locations and CLAP_PATH")
{
    ScopedJuceInitialiser_GUI juce;
    ClapPluginFormat format;
    CHECK (format.getDefaultLocationsToSearch().getNumPaths() >= 2);
}

TEST_CASE ("CLAP refcounts shared DSO across multiple instances and guards undersized buffers")
{
    ScopedJuceInitialiser_GUI juce;
    const File module (DISHSOAP_TEST_CLAP_PATH);
    REQUIRE (module.existsAsFile());

    ClapPluginFormat format;
    OwnedArray<PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, module.getFullPathName());
    REQUIRE (descriptions.size() == 1);

    String error1, error2;
    auto first = format.createInstanceFromDescription (*descriptions[0], 48000.0, 64, error1);
    auto second = format.createInstanceFromDescription (*descriptions[0], 48000.0, 64, error2);
    REQUIRE (first != nullptr);
    REQUIRE (second != nullptr);
    first->prepareToPlay (48000.0, 64);
    second->prepareToPlay (48000.0, 64);

    // Destroy the first instance; the shared CLAP DSO must remain initialized for the second.
    first.reset();

    // Also pass an undersized mono buffer into a stereo CLAP instance (no null/dangling channel pointer).
    AudioBuffer<float> mono (1, 64);
    FloatVectorOperations::fill (mono.getWritePointer (0), 1.0f, 64);
    MidiBuffer midi;
    second->processBlock (mono, midi);
    CHECK (mono.getSample (0, 0) == Catch::Approx (0.5f));
}
