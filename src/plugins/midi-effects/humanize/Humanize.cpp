#include "Humanize.h"
#include "HumanizeEditor.h"
#include "dsp/MidiNoteRules.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout HumanizeProcessor::layout()
    {
        APVTS::ParameterLayout result;
        result.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "curve", 1 }, "Velocity Curve",
            juce::StringArray { "Natural", "Soft", "Hard", "Fixed", "Compress", "Expand" }, 0));
        result.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "amount", 1 }, "Curve Amount",
            juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.35f));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "fixed", 1 }, "Fixed Velocity", 1, 127, 100));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "velrand", 1 }, "Velocity Random", 0, 40, 5));
        result.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "timing", 1 }, "Maximum Delay",
            juce::NormalisableRange<float> (0.0f, 50.0f, 0.1f, 0.55f), 8.0f));
        result.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { "seed", 1 }, "Random Seed", 1, 9999, 1701));
        return result;
    }

    HumanizeProcessor::HumanizeProcessor()
        : PluginBase ("Dish Soap Humanize", layout(), Kind::midiEffect)
    {
        curveParam = apvts.getRawParameterValue ("curve");
        amountParam = apvts.getRawParameterValue ("amount");
        fixedParam = apvts.getRawParameterValue ("fixed");
        velocityRandomParam = apvts.getRawParameterValue ("velrand");
        timingParam = apvts.getRawParameterValue ("timing");
        seedParam = apvts.getRawParameterValue ("seed");
        factoryPresets = {
            { "Init Subtle Humanize", {} },
            { "Natural Tight", { { "amount", 0.15f }, { "velrand", 2.0f }, { "timing", 3.0f } } },
            { "Pocket Loose", { { "amount", 0.30f }, { "velrand", 8.0f }, { "timing", 22.0f } } },
            { "Drums Alive", { { "curve", 5.0f }, { "amount", 0.25f }, { "velrand", 11.0f }, { "timing", 9.0f } } },
            { "Soft Touch", { { "curve", 1.0f }, { "amount", 0.72f }, { "velrand", 4.0f }, { "timing", 6.0f } } },
            { "Hard Accents", { { "curve", 2.0f }, { "amount", 0.65f }, { "velrand", 5.0f }, { "timing", 5.0f } } },
            { "Even Dynamics", { { "curve", 4.0f }, { "amount", 0.8f }, { "velrand", 2.0f }, { "timing", 4.0f } } },
            { "Machine 100", { { "curve", 3.0f }, { "amount", 1.0f }, { "fixed", 100.0f }, { "velrand", 0.0f }, { "timing", 0.0f } } },
            { "Wide Expression", { { "curve", 5.0f }, { "amount", 0.7f }, { "velrand", 3.0f }, { "timing", 7.0f } } },
            { "Late Night", { { "curve", 1.0f }, { "amount", 0.45f }, { "velrand", 7.0f }, { "timing", 38.0f } } }
        };
    }

    juce::AudioProcessorEditor* HumanizeProcessor::createEditor() { return new HumanizeEditor (*this); }

    void HumanizeProcessor::prepareToPlay (double rate, int)
    {
        hostRate = rate;
        sampleCounter = 0;
        nextToken = 1;
        lastSeed = juce::jmax (1, (int) seedParam->load());
        randomState = (std::uint32_t) lastSeed;
        active = {};
        scheduler.reset();
    }

    void HumanizeProcessor::emitScheduled (const juce::MidiMessage& message, std::uint32_t token)
    {
        const int channel = message.getChannel() - 1;
        const int note = message.getNoteNumber();
        auto& item = active[(size_t) channel][(size_t) note];
        if (! item.active || item.token != token) return;
        if (message.isNoteOn()) item.sounding = true;
        else if (message.isNoteOff()) item = {};
    }

    void HumanizeProcessor::releaseNoteNow (int channel, int note, int at, juce::MidiBuffer& output)
    {
        auto& item = active[(size_t) (channel - 1)][(size_t) note];
        if (! item.active) return;
        scheduler.cancelToken (item.token);
        if (item.sounding) output.addEvent (juce::MidiMessage::noteOff (channel, note), at);
        item = {};
    }

    void HumanizeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        struct Input { juce::MidiMessage message; int offset = 0; };
        std::array<Input, 512> input {};
        int count = 0;
        for (const auto metadata : midi)
            if (count < (int) input.size()) input[(size_t) count++] = { metadata.getMessage(), metadata.samplePosition };
        midi.clear();

        const auto curve = (dsp::VelocityCurve) juce::jlimit (0, 5, (int) curveParam->load());
        const float amount = juce::jlimit (0.0f, 1.0f, amountParam->load());
        const float fixed = juce::jlimit (1.0f, 127.0f, fixedParam->load()) / 127.0f;
        const float velocityRandom = juce::jlimit (0.0f, 40.0f, velocityRandomParam->load());
        const float timingMs = juce::jlimit (0.0f, 50.0f, timingParam->load());
        const int requestedSeed = juce::jmax (1, (int) seedParam->load());
        if (requestedSeed != lastSeed)
        {
            lastSeed = requestedSeed;
            randomState = (std::uint32_t) lastSeed;
        }
        auto emit = [this, &midi] (int first, int end)
        {
            scheduler.emitRange (sampleCounter, first, end, midi,
                [this] (const juce::MidiMessage& message, std::uint32_t token, int)
                { emitScheduled (message, token); });
        };

        int cursor = 0;
        for (int index = 0; index < count; ++index)
        {
            const auto& message = input[(size_t) index].message;
            const int at = juce::jlimit (0, juce::jmax (0, buffer.getNumSamples() - 1), input[(size_t) index].offset);
            emit (cursor, at); cursor = at;
            if (message.isNoteOn())
            {
                const int channel = message.getChannel(), note = message.getNoteNumber();
                releaseNoteNow (channel, note, at, midi);
                const float velocityNoise = dsp::randomBipolar (randomState) * velocityRandom / 127.0f;
                const float shaped = dsp::shapeVelocity (message.getFloatVelocity(), curve, amount, fixed);
                const float outputVelocity = juce::jlimit (1.0f / 127.0f, 1.0f, shaped + velocityNoise);
                const float delayUnit = 0.5f * (dsp::randomBipolar (randomState) + 1.0f);
                const float delayMs = timingMs * delayUnit;
                const auto due = sampleCounter + at + (std::int64_t) std::llround (delayMs * 0.001 * hostRate);
                auto& item = active[(size_t) (channel - 1)][(size_t) note];
                item = { nextToken++, due, true, false, false };
                if (nextToken == 0) nextToken = 1;
                const auto noteOn = juce::MidiMessage::noteOn (channel, note, outputVelocity);
                if (! scheduler.schedule (noteOn, due, item.token))
                {
                    midi.addEvent (noteOn, at);
                    item.sounding = true;
                }
                uiInputVelocity.store (juce::roundToInt (message.getFloatVelocity() * 127.0f), std::memory_order_relaxed);
                uiOutputVelocity.store (juce::roundToInt (outputVelocity * 127.0f), std::memory_order_relaxed);
                uiDelayMs.store (delayMs, std::memory_order_relaxed);
                uiPulse.fetch_add (1, std::memory_order_relaxed);
                {
                    // The display's history: this note as played and as sent.
                    const auto playedVelocity = (std::uint32_t) juce::jlimit (
                        0, 127, juce::roundToInt (message.getFloatVelocity() * 127.0f));
                    const auto sentVelocity = (std::uint32_t) juce::jlimit (
                        0, 127, juce::roundToInt (outputVelocity * 127.0f));
                    const auto delayTenths = (std::uint32_t) juce::jlimit (0, 1023, juce::roundToInt (delayMs * 10.0f));
                    const auto written = uiHistoryCount.load (std::memory_order_relaxed);
                    uiHistory[(size_t) (written % (std::uint32_t) uiHistorySize)].store (
                        playedVelocity | (sentVelocity << 7) | (delayTenths << 14), std::memory_order_relaxed);
                    uiHistoryCount.store (written + 1, std::memory_order_relaxed);
                }
            }
            else if (message.isNoteOff())
            {
                const int channel = message.getChannel(), note = message.getNoteNumber();
                auto& item = active[(size_t) (channel - 1)][(size_t) note];
                if (item.active && ! item.releaseQueued)
                {
                    const float delayUnit = 0.5f * (dsp::randomBipolar (randomState) + 1.0f);
                    const auto randomDue = sampleCounter + at + (std::int64_t) std::llround (
                        timingMs * delayUnit * 0.001 * hostRate);
                    const auto due = juce::jmax (item.onDue + 1, randomDue);
                    item.releaseQueued = true;
                    if (! scheduler.schedule (juce::MidiMessage::noteOff (channel, note), due, item.token))
                        releaseNoteNow (channel, note, at, midi);
                }
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                const int channel = message.getChannel();
                for (int note = 0; note < 128; ++note) releaseNoteNow (channel, note, at, midi);
                midi.addEvent (message, at);
            }
            else midi.addEvent (message, at);
        }
        emit (cursor, buffer.getNumSamples());
        sampleCounter += buffer.getNumSamples();
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::HumanizeProcessor();
}
#endif
