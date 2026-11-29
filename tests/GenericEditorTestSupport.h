#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace generic_editor_test
{
    class Processor final : public juce::AudioProcessor
    {
    public:
        Processor()
        {
            addParameter (new juce::AudioParameterFloat (
                { "frequency", 1 }, "Filter frequency", { 20.0f, 20000.0f }, 1000.0f,
                juce::AudioParameterFloatAttributes().withLabel ("Hz")
                    .withStringFromValueFunction ([] (float value, int) { return juce::String (value, 1); })
                    .withValueFromStringFunction ([] (const juce::String& value) { return value.getFloatValue(); })));
            addParameter (new juce::AudioParameterBool ({ "enabled", 1 }, "Filter enabled", false));
            addParameter (new juce::AudioParameterChoice (
                { "mode", 1 }, "Filter mode", { "Low", "Band", "High" }, 0));
            addParameter (new juce::AudioParameterChoice (
                { "slope", 1 }, "Filter slope", { "Gentle", "Steep" }, 0));
        }
        const juce::String getName() const override { return "Generic editor regression"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    template <typename Type>
    Type* find (juce::Component& root, const juce::String& title = {})
    {
        if (auto* found = dynamic_cast<Type*> (&root);
            found != nullptr && (title.isEmpty() || found->getTitle() == title))
            return found;
        for (auto* child : root.getChildren())
            if (auto* found = find<Type> (*child, title)) return found;
        return nullptr;
    }

    struct GestureProbe : juce::AudioProcessorParameter::Listener
    {
        explicit GestureProbe (juce::AudioProcessorParameter& p) : parameter (p) { parameter.addListener (this); }
        ~GestureProbe() override { parameter.removeListener (this); }
        void parameterValueChanged (int, float) override { ++changes; }
        void parameterGestureChanged (int, bool starting) override { starting ? ++begins : ++ends; }
        juce::AudioProcessorParameter& parameter;
        int changes = 0, begins = 0, ends = 0;
    };

    inline bool isReachable (juce::AccessibilityHandler& root,
                             const juce::AccessibilityHandler* target, int depth = 0)
    {
        if (&root == target) return true;
        if (depth >= 32) return false;
        for (auto* child : root.getChildren())
            if (isReachable (*child, target, depth + 1)) return true;
        return false;
    }
}
