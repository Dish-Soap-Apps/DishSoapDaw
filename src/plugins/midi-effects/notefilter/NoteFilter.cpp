#include "NoteFilter.h"
#include "NoteFilterEditor.h"
#include "dsp/MidiNoteRules.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout NoteFilterProcessor::layout()
    {
        APVTS::ParameterLayout result;
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "low", 1 }, "Lowest Note", 0, 127, 0));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "high", 1 }, "Highest Note", 0, 127, 127));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "minvel", 1 }, "Minimum Velocity", 1, 127, 1));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "maxvel", 1 }, "Maximum Velocity", 1, 127, 127));
        juce::StringArray channels { "Any" };
        for (int channel = 1; channel <= 16; ++channel) channels.add (juce::String (channel));
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "channel", 1 }, "Channel", channels, 0));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "transpose", 1 }, "Transpose", -24, 24, 0));
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "root", 1 }, "Root",
            juce::StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "scale", 1 }, "Scale",
            juce::StringArray { "Chromatic", "Major", "Minor", "Major Pentatonic", "Minor Pentatonic", "Blues" }, 0));
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "policy", 1 }, "Outside Scale",
            juce::StringArray { "Block", "Nearest", "Down", "Up" }, 0));
        return result;
    }

    NoteFilterProcessor::NoteFilterProcessor()
        : PluginBase ("Dish Soap Note Filter", layout(), Kind::midiEffect)
    {
        lowParam = apvts.getRawParameterValue ("low");
        highParam = apvts.getRawParameterValue ("high");
        minVelocityParam = apvts.getRawParameterValue ("minvel");
        maxVelocityParam = apvts.getRawParameterValue ("maxvel");
        channelParam = apvts.getRawParameterValue ("channel");
        transposeParam = apvts.getRawParameterValue ("transpose");
        rootParam = apvts.getRawParameterValue ("root");
        scaleParam = apvts.getRawParameterValue ("scale");
        policyParam = apvts.getRawParameterValue ("policy");
        factoryPresets = {
            { "Init All Notes", {} },
            { "Bass Only", { { "high", 47.0f } } },
            { "Lead Range", { { "low", 60.0f }, { "high", 96.0f } } },
            { "Ghost Note Gate", { { "minvel", 46.0f } } },
            { "Hard Hits Only", { { "minvel", 92.0f } } },
            { "C Major Guard", { { "scale", 1.0f }, { "policy", 0.0f } } },
            { "A Minor Nearest", { { "root", 9.0f }, { "scale", 2.0f }, { "policy", 1.0f } } },
            { "E Minor Pentatonic", { { "root", 4.0f }, { "scale", 4.0f }, { "policy", 2.0f } } },
            { "C Blues Up", { { "scale", 5.0f }, { "policy", 3.0f } } },
            { "Octave Up", { { "transpose", 12.0f } } }
        };
    }

    juce::AudioProcessorEditor* NoteFilterProcessor::createEditor() { return new NoteFilterEditor (*this); }

    void NoteFilterProcessor::prepareToPlay (double, int)
    {
        for (auto& channel : mappedNotes) channel.fill (-1);
        for (auto& channel : outputRefCount) channel.fill (0);
        for (auto& channel : heldKeys) channel.fill (false);
        uiInputNote.store (-1); uiOutputNote.store (-1); uiPassed.store (false);
        uiLastReason.store (0);
        publishKeys();
    }

    // Display only: which keys are held coming in, which notes they are
    // sounding going out, and which held keys were stopped.
    void NoteFilterProcessor::publishKeys() noexcept
    {
        std::array<std::uint64_t, 2> played {}, sent {}, stopped {};
        for (size_t channel = 0; channel < heldKeys.size(); ++channel)
            for (size_t note = 0; note < 128; ++note)
            {
                const int mapped = mappedNotes[channel][note];
                if (mapped >= 0 && mapped < 128)
                    sent[(size_t) mapped >> 6] |= std::uint64_t (1) << (mapped & 63);
                if (! heldKeys[channel][note]) continue;
                const auto bit = std::uint64_t (1) << (note & 63);
                played[note >> 6] |= bit;
                if (mapped < 0) stopped[note >> 6] |= bit;
            }
        for (size_t word = 0; word < 2; ++word)
        {
            uiPlayedKeys[word].store (played[word], std::memory_order_relaxed);
            uiSentKeys[word].store (sent[word], std::memory_order_relaxed);
            uiStoppedKeys[word].store (stopped[word], std::memory_order_relaxed);
        }
    }

    void NoteFilterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ignoreUnused (buffer);
        struct Input { juce::MidiMessage message; int offset = 0; };
        std::array<Input, 512> input {};
        int count = 0;
        for (const auto metadata : midi)
            if (count < (int) input.size()) input[(size_t) count++] = { metadata.getMessage(), metadata.samplePosition };
        midi.clear();

        const int low = juce::jmin ((int) lowParam->load(), (int) highParam->load());
        const int high = juce::jmax ((int) lowParam->load(), (int) highParam->load());
        const int minVelocity = juce::jmin ((int) minVelocityParam->load(), (int) maxVelocityParam->load());
        const int maxVelocity = juce::jmax ((int) minVelocityParam->load(), (int) maxVelocityParam->load());
        const int selectedChannel = juce::jlimit (0, 16, (int) channelParam->load());
        const int transpose = juce::jlimit (-24, 24, (int) transposeParam->load());
        const int root = juce::jlimit (0, 11, (int) rootParam->load());
        const auto scale = (dsp::Scale) juce::jlimit (0, 5, (int) scaleParam->load());
        const auto policy = (dsp::ScalePolicy) juce::jlimit (0, 3, (int) policyParam->load());
        bool keysChanged = false;   // the display's key state is stale

        for (int index = 0; index < count; ++index)
        {
            const auto& message = input[(size_t) index].message;
            const int at = juce::jlimit (0, juce::jmax (0, buffer.getNumSamples() - 1), input[(size_t) index].offset);
            if (message.isNoteOn())
            {
                const int channel = message.getChannel();
                const int inputNote = message.getNoteNumber();
                auto& mapped = mappedNotes[(size_t) (channel - 1)][(size_t) inputNote];
                auto& refCounts = outputRefCount[(size_t) (channel - 1)];
                if (mapped >= 0)
                {
                    if (refCounts[(size_t) mapped] > 0) --refCounts[(size_t) mapped];
                    if (refCounts[(size_t) mapped] == 0)
                        midi.addEvent (juce::MidiMessage::noteOff (channel, mapped), at);
                }
                mapped = -1;
                const int velocity = juce::jlimit (1, 127, juce::roundToInt (message.getFloatVelocity() * 127.0f));
                int outputNote = -1;
                if ((selectedChannel == 0 || selectedChannel == channel)
                    && inputNote >= low && inputNote <= high
                    && velocity >= minVelocity && velocity <= maxVelocity)
                {
                    outputNote = dsp::conformToScale (juce::jlimit (0, 127, inputNote + transpose),
                                                      root, scale, policy);
                }
                if (outputNote >= 0)
                {
                    auto noteOn = message;
                    noteOn.setNoteNumber (outputNote);
                    midi.addEvent (noteOn, at);
                    mapped = outputNote;
                    ++refCounts[(size_t) outputNote];
                }
                uiInputNote.store (inputNote, std::memory_order_relaxed);
                uiOutputNote.store (outputNote, std::memory_order_relaxed);
                uiPassed.store (outputNote >= 0, std::memory_order_relaxed);
                uiPulse.fetch_add (1, std::memory_order_relaxed);

                // For the display: the key is down, and why it was stopped if it was.
                int reason = 0;
                if (! (selectedChannel == 0 || selectedChannel == channel))      reason = 1;
                else if (inputNote < low || inputNote > high)                     reason = 2;
                else if (velocity < minVelocity || velocity > maxVelocity)        reason = 3;
                else if (outputNote < 0)                                          reason = 4;
                uiLastReason.store (reason, std::memory_order_relaxed);
                heldKeys[(size_t) (channel - 1)][(size_t) inputNote] = true;
                keysChanged = true;
            }
            else if (message.isNoteOff())
            {
                const int channel = message.getChannel();
                heldKeys[(size_t) (channel - 1)][(size_t) message.getNoteNumber()] = false;
                keysChanged = true;
                auto& mapped = mappedNotes[(size_t) (channel - 1)][(size_t) message.getNoteNumber()];
                auto& refCounts = outputRefCount[(size_t) (channel - 1)];
                if (mapped >= 0)
                {
                    if (refCounts[(size_t) mapped] > 0) --refCounts[(size_t) mapped];
                    if (refCounts[(size_t) mapped] == 0)
                    {
                        auto noteOff = message;
                        noteOff.setNoteNumber (mapped);
                        midi.addEvent (noteOff, at);
                    }
                    mapped = -1;
                }
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                mappedNotes[(size_t) (message.getChannel() - 1)].fill (-1);
                outputRefCount[(size_t) (message.getChannel() - 1)].fill (0);
                heldKeys[(size_t) (message.getChannel() - 1)].fill (false);
                keysChanged = true;
                midi.addEvent (message, at);
            }
            else midi.addEvent (message, at);
        }
        if (keysChanged)
            publishKeys();
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::NoteFilterProcessor();
}
#endif
