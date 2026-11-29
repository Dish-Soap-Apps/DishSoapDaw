#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include <cmath>
#include <limits>
#include <set>
#include <vector>
#include "SimpleEditor.h"
#include "dsp/LatencyMatchedBypass.h"

namespace dishsoap
{
        // Common base for every bundled Dish Soap plugin. It owns the parameter tree
    // (juce::AudioProcessorValueTreeState), implements human-readable state
    // save/load through it (so presets are structured params, as docs/ARCHITECTURE.md
    // requires), and fills in the AudioProcessor boilerplate that's identical
    // across our effects and instruments.
    //
    // Derived plugins implement prepareToPlay / processBlock / getName and pass
    // a parameter layout + bus config up. They get a styled editor for free.
    class PluginBase : public juce::AudioProcessor
    {
    public:
        // A bundled plugin is one of five kinds. synth = instrument (output bus
        // only, accepts MIDI); synthWithInput adds a matched capture/input bus;
        // effect = audio in→out; midiEffect = also audio
        // in→out (so it fits the host's uniform stereo-buffer path) but accepts
        // AND produces MIDI — it transforms the note stream (the arpeggiator).
        // effectWithMidi is an audio insert that consumes notes but emits audio,
        // used by processors such as a vocoder with an internal carrier synth.
        enum class Kind { effect, effectWithMidi, synth, synthWithInput, midiEffect };

    private:
        static BusesProperties makeBuses (Kind kind, bool hasSidechain,
                                          int numOutputBuses)
        {
            BusesProperties buses;
            if (kind != Kind::synth)
            {
                buses = buses.withInput ("Input", juce::AudioChannelSet::stereo(), true);
                if (hasSidechain)
                    buses = buses.withInput ("Sidechain", juce::AudioChannelSet::stereo(), false);
            }

            buses = buses.withOutput ("Output", juce::AudioChannelSet::stereo(), true);
            for (int bus = 1; bus < juce::jmax (1, numOutputBuses); ++bus)
                buses = buses.withOutput ("Out " + juce::String (bus + 1),
                                          juce::AudioChannelSet::stereo(), false);
            return buses;
        }

    public:

        PluginBase (juce::String nameToUse,
                    juce::AudioProcessorValueTreeState::ParameterLayout layout,
                    Kind kindToUse,
                    bool hasSidechain = false,
                    int numOutputBuses = 1)
            : AudioProcessor (makeBuses (kindToUse, hasSidechain, numOutputBuses)),
              apvts (*this, nullptr, "PARAMS", std::move (layout)),
              pluginName (std::move (nameToUse)),
              kind (kindToUse)
        {}

        // Back-compat overload for the existing effects/instruments.
        PluginBase (juce::String nameToUse,
                    juce::AudioProcessorValueTreeState::ParameterLayout layout,
                    bool isSynth,
                    bool hasSidechain = false,
                    int numOutputBuses = 1)
            : PluginBase (std::move (nameToUse), std::move (layout),
                          isSynth ? Kind::synth : Kind::effect,
                          hasSidechain, numOutputBuses)
        {}

        // ── State (structured + human-readable, used by our preset system) ────
        void getStateInformation (juce::MemoryBlock& dest) override
        {
            if (auto xml = createParameterStateXml())
                copyXmlToBinary (*xml, dest);
        }

        void setStateInformation (const void* data, int size) override
        {
            if (auto xml = getXmlFromBinary (data, size))
                restoreParameterStateXml (*xml);
        }

        // ── Boilerplate ───────────────────────────────────────────────────────
        const juce::String getName() const override     { return pluginName; }
        bool acceptsMidi() const override                { return kind != Kind::effect; }
        bool producesMidi() const override               { return kind == Kind::midiEffect; }
        bool isMidiEffect() const override               { return kind == Kind::midiEffect; }
        double getTailLengthSeconds() const override     { return tailSeconds; }

        void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            if (! latencyBypass.isPrepared())
            {
                juce::AudioProcessor::processBlockBypassed (buffer, midi);
                return;
            }
            const juce::ScopedValueSetter<bool> requested (hostBypassed, true);
            processBlock (buffer, midi);
        }

        // Factory presets are exposed as VST3/AU "programs", so they show up in
        // ANY host's preset menu — not just ours. A derived plugin fills
        // `factoryPresets` in its constructor (paramID → value, in real units).
        int getNumPrograms() override
        {
            return juce::jmax (1, (int) factoryPresets.size());
        }
        int getCurrentProgram() override { return currentProgram; }
        void setCurrentProgram (int index) override
        {
            if (! juce::isPositiveAndBelow (index, (int) factoryPresets.size()))
                return;
            currentProgram = index;

            // A preset lists only the params it actually shapes, so everything
            // it omits has to fall back to the plugin default first. Without
            // this, recalling a preset depends on whichever program was loaded
            // before it — e.g. an LFO depth left over from the previous preset
            // would keep modulating under a preset that never mentions the LFO.
            for (auto* p : getParameters())
                p->setValueNotifyingHost (p->getDefaultValue());

            for (const auto& [id, value] : factoryPresets[(size_t) index].values)
                if (auto* p = apvts.getParameter (id))
                    p->setValueNotifyingHost (p->convertTo0to1 (value));

            // Stateful instruments keep pads, samples, pattern grids, wavetables,
            // etc. outside the APVTS. A factory program may carry an opaque,
            // versionable payload for the derived processor to restore after
            // its parameter snapshot. Existing two-field presets remain valid.
            const auto& extra = factoryPresets[(size_t) index].extraState;
            if (extra.isNotEmpty())
                applyFactoryPresetExtraState (extra);
        }
        const juce::String getProgramName (int index) override
        {
            return juce::isPositiveAndBelow (index, (int) factoryPresets.size())
                       ? factoryPresets[(size_t) index].name : juce::String ("Default");
        }
        void changeProgramName (int, const juce::String&) override {}

        bool hasEditor() const override                  { return true; }
        juce::AudioProcessorEditor* createEditor() override
        {
            return new SimpleEditor (*this, apvts, pluginName);
        }

        bool isBusesLayoutSupported (const BusesLayout& layouts) const override
        {
            const auto out = layouts.getMainOutputChannelSet();
            if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
                return false;
            if (kind != Kind::synth && out != layouts.getMainInputChannelSet())
                return false;
            if (layouts.inputBuses.size() > 1)
            {
                const auto side = layouts.getChannelSet (true, 1);
                if (! side.isDisabled() && side != juce::AudioChannelSet::mono()
                                       && side != juce::AudioChannelSet::stereo())
                    return false;
            }
            for (int bus = 1; bus < layouts.outputBuses.size(); ++bus)
            {
                const auto aux = layouts.getChannelSet (false, bus);
                if (! aux.isDisabled() && aux != juce::AudioChannelSet::mono()
                                      && aux != juce::AudioChannelSet::stereo())
                    return false;
            }
            return true;
        }

        juce::AudioProcessorValueTreeState apvts;

    protected:
        void prepareLatencyMatchedBypass (double rate, int maximumBlock)
        { latencyBypass.prepare (rate, maximumBlock, getLatencySamples()); }

        template <typename WetProcessor>
        void processWithLatencyMatchedBypass (juce::AudioBuffer<float>& buffer, WetProcessor&& wet)
        { latencyBypass.process (buffer, hostBypassed, std::forward<WetProcessor> (wet)); }

        // The coefficient R of the one-pole DC blocker y = x - x1 + R * y1 that
        // many of the plug-ins end with. They were written with 0.995, which is
        // a 38 Hz corner at 48 kHz but 76 Hz at 96 kHz and 153 Hz at 192 kHz, so
        // the same patch lost its low end as the sample rate went up. This is
        // the same 38 Hz corner at whatever rate the host runs: 0.995 at
        // 48 kHz, so sessions at that rate sound as they did.
        float outputDcCoefficient() noexcept
        {
            const double rate = getSampleRate();
            if (std::abs (rate - dcCoefficientRate) > 0.5 && rate > 0.0)
            {
                dcCoefficientRate = rate;
                dcCoefficient = (float) std::exp (-juce::MathConstants<double>::twoPi * 38.29 / rate);
            }
            return dcCoefficient;
        }

        // Reject damaged upstream samples before they can poison persistent
        // filter/delay state. Finite audio (including legitimate > 0 dBFS) is unchanged.
        static void sanitiseAudioInput (juce::AudioBuffer<float>& buffer) noexcept
        {
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                {
                    auto& sample = buffer.getWritePointer (ch)[i];
                    if (! std::isfinite (sample)) sample = 0.0f;
                }
        }

    private:
        dsp::LatencyMatchedBypass latencyBypass;
        double dcCoefficientRate = 48000.0;
        float dcCoefficient = 0.995f;
        bool hostBypassed = false;

    protected:
        std::unique_ptr<juce::XmlElement> createParameterStateXml()
        {
            auto xml = apvts.copyState().createXml();
            if (xml != nullptr) xml->setAttribute ("dishsoapFactoryProgram", currentProgram);
            return xml;
        }

        static bool isValidParameterStateXml (const juce::XmlElement& xml)
        {
            if (! xml.hasTagName ("PARAMS")) return false;
            // Reject non-finite values before APVTS can publish them to DSP.
            for (const auto* child : xml.getChildIterator())
                if (child->hasAttribute ("value")
                    && (! std::isfinite (child->getDoubleAttribute ("value"))
                        || std::abs (child->getDoubleAttribute ("value")) > std::numeric_limits<float>::max()))
                    return false;
            return true;
        }

        bool restoreParameterStateXml (const juce::XmlElement& xml)
        {
            if (! isValidParameterStateXml (xml)) return false;
            auto restored = juce::ValueTree::fromXml (xml);
            // Old projects lack controls added by later versions. Fill those
            // defaults in the replacement snapshot, not from the previous rig.
            for (auto* parameter : getParameters())
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
                {
                    if (restored.getChildWithProperty ("id", ranged->paramID).isValid()) continue;
                    juce::ValueTree value ("PARAM");
                    value.setProperty ("id", ranged->paramID, nullptr);
                    value.setProperty ("value", valueForParameterMissingFromState (
                        ranged->paramID, ranged->convertFrom0to1 (ranged->getDefaultValue())), nullptr);
                    restored.addChild (value, -1, nullptr);
                }
            apvts.replaceState (restored);
            currentProgram = juce::jlimit (0, getNumPrograms() - 1,
                xml.getIntAttribute ("dishsoapFactoryProgram", 0));
            return true;
        }

        float tailSeconds = 0.0f;   // derived sets this for reverbs/delays (PDC/tails)

        // Factory presets: a derived plugin populates this in its constructor.
        struct FactoryPreset
        {
            FactoryPreset() = default;
            FactoryPreset (juce::String presetName,
                           std::vector<std::pair<juce::String, float>> presetValues,
                           juce::String presetExtraState = {})
                : name (std::move (presetName)),
                  values (std::move (presetValues)),
                  extraState (std::move (presetExtraState))
            {}

            juce::String name;
            std::vector<std::pair<juce::String, float>> values;   // paramID → real-unit value
            juce::String extraState;   // optional derived-plugin payload (XML, JSON, key, base64…)
        };
        virtual void applyFactoryPresetExtraState (const juce::String&) {}

        // A saved state from before `paramID` existed gets this value (real
        // units). Normally the parameter's default; override when a new
        // control's default would change how existing projects sound.
        virtual float valueForParameterMissingFromState (const juce::String& paramID,
                                                         float defaultValue) const
        {
            juce::ignoreUnused (paramID);
            return defaultValue;
        }
    public:
        // The rules for a bank that starts on a neutral "Init" program; the
        // constructors of banks that follow them assert it.
        juce::Result validateFactoryPrograms()
        {
            if (factoryPresets.empty())
                return juce::Result::fail ("Factory program bank is empty");
            if (! factoryPresets.front().name.startsWithIgnoreCase ("Init"))
                return juce::Result::fail ("The first factory program must be Init");
            return validateFactoryProgramValues();
        }

        // Every bank: unique names, known parameters, finite values in range.
        // An out-of-range value is silently clamped when the program loads.
        juce::Result validateFactoryProgramValues()
        {
            std::set<juce::String> names;
            for (const auto& preset : factoryPresets)
            {
                const auto normalizedName = preset.name.trim().toLowerCase();
                if (normalizedName.isEmpty())
                    return juce::Result::fail ("A factory program has no name");
                if (! names.insert (normalizedName).second)
                    return juce::Result::fail ("Duplicate factory program: " + preset.name);

                std::set<juce::String> ids;
                for (const auto& [id, value] : preset.values)
                {
                    if (! ids.insert (id).second)
                        return juce::Result::fail (preset.name + " repeats parameter " + id);
                    auto* parameter = apvts.getParameter (id);
                    if (parameter == nullptr)
                        return juce::Result::fail (preset.name + " references unknown parameter " + id);
                    if (! std::isfinite (value))
                        return juce::Result::fail (preset.name + " has a non-finite value for " + id);
                    const auto& range = parameter->getNormalisableRange();
                    const auto tolerance = std::max (1.0e-5f, std::abs (range.end - range.start) * 1.0e-6f);
                    if (value < range.start - tolerance || value > range.end + tolerance)
                        return juce::Result::fail (preset.name + " is out of range for " + id);
                }
            }
            return juce::Result::ok();
        }

    protected:
        std::vector<FactoryPreset> factoryPresets;
        int currentProgram = 0;

    private:
        juce::String pluginName;
        Kind kind = Kind::effect;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginBase)
    };
}
