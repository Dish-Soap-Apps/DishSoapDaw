#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>
#include <iostream>
#include <set>

struct AuditTransport final : juce::AudioPlayHead
{
    juce::int64 samples = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo position;
        position.setTimeInSamples (samples);
        position.setTimeInSeconds ((double) samples / 48000.0);
        position.setBpm (120.0);
        position.setTimeSignature (TimeSignature { 4, 4 });
        position.setPpqPosition ((double) samples / 24000.0);
        position.setIsPlaying (true);
        return position;
    }
};

// Opt-in integration audit of the actual built VST3s. No device or GUI editor
// is opened. A quiet/sample-dependent program is reported, not misclassified
// as a failure; musical usefulness still needs independent listening.
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialise;
    if (argc != 2) return 2;
    juce::StringArray paths;
    juce::File (juce::String::fromUTF8 (argv[1])).readLines (paths);
    juce::VST3PluginFormat format;
    int failures = 0, plugins = 0, programs = 0;
    for (const auto& path : paths)
    {
        if (path.isEmpty()) continue;
        juce::OwnedArray<juce::PluginDescription> descriptions;
        format.findAllTypesForFile (descriptions, path);
        if (descriptions.isEmpty()) { std::cerr << "FAIL scan " << path << '\n'; ++failures; continue; }
        juce::String error;
        AuditTransport transport;
        auto processor = format.createInstanceFromDescription (*descriptions[0], 48000.0, 257, error);
        if (processor == nullptr) { std::cerr << "FAIL load " << path << ": " << error << '\n'; ++failures; continue; }
        ++plugins;
        processor->setPlayHead (&transport);
        float peak = 0.0f;
        int quiet = 0;
        const int declaredCount = processor->getNumPrograms();
        const int count = juce::jmax (1, declaredCount);
        std::set<juce::String> names;
        for (int program = 0; program < count; ++program)
        {
            if (declaredCount > 0) ++programs;
            transport.samples = 0;
            processor->setCurrentProgram (program);
            const auto name = processor->getProgramName (program);
            if (declaredCount > 0 && (name.trim().isEmpty() || ! names.insert (name.toLowerCase()).second))
            { std::cerr << "FAIL program name " << processor->getName() << ' ' << program << '\n'; ++failures; }
            processor->setRateAndBufferSizeDetails (48000.0, 257);
            processor->prepareToPlay (48000.0, 257);
            float programPeak = 0.0f;
            bool valid = true;
            for (int block = 0; block < 96; ++block)
            {
                const int samples = block % 3 == 0 ? 1 : block % 3 == 1 ? 64 : 257;
                juce::AudioBuffer<float> audio (juce::jmax (2, processor->getTotalNumOutputChannels(),
                                                           processor->getTotalNumInputChannels()), samples);
                audio.clear();
                if (processor->getTotalNumInputChannels() > 0)
                    for (int channel = 0; channel < processor->getTotalNumInputChannels(); ++channel)
                        for (int i = 0; i < samples; ++i)
                            audio.setSample (channel, i, .12f * (float) std::sin (
                                (double) (transport.samples + i) * juce::MathConstants<double>::twoPi * 220.0 / 48000.0));
                juce::MidiBuffer midi;
                if (processor->acceptsMidi() && block == 0)
                {
                    midi.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
                    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 85), 0);
                }
                if (block == 64) midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                processor->processBlock (audio, midi);
                transport.samples += samples;
                for (int channel = 0; channel < processor->getTotalNumOutputChannels(); ++channel)
                    for (int i = 0; i < samples; ++i)
                    {
                        const auto sample = audio.getSample (channel, i);
                        valid &= std::isfinite (sample);
                        programPeak = std::max (programPeak, std::abs (sample));
                    }
            }
            for (auto* parameter : processor->getParameters()) valid &= std::isfinite (parameter->getValue());
            if (! valid || programPeak > 8.0f)
            { std::cerr << "FAIL output " << processor->getName() << " / " << name << " peak=" << programPeak << '\n'; ++failures; }
            if (programPeak < 1.0e-7f) ++quiet;
            peak = std::max (peak, programPeak);
            processor->releaseResources();
        }
        juce::MemoryBlock state;
        std::vector<float> values;
        for (auto* parameter : processor->getParameters()) values.push_back (parameter->getValue());
        processor->getStateInformation (state);
        processor->setCurrentProgram (0);
        processor->setStateInformation (state.getData(), (int) state.getSize());
        if (declaredCount > 0 && processor->getCurrentProgram() != count - 1)
        { std::cerr << "FAIL program recall " << processor->getName() << '\n'; ++failures; }
        for (int index = 0; index < processor->getParameters().size(); ++index)
            if (std::abs (processor->getParameters()[index]->getValue() - values[(size_t) index]) > 1.0e-5f)
            {
                std::cerr << "FAIL recall " << processor->getName() << " / "
                          << processor->getParameters()[index]->getName (100) << '\n';
                ++failures;
            }
        std::cout << processor->getName() << "\tprograms=" << declaredCount << "\tpeak=" << peak
                  << "\tquiet=" << quiet << "\tstateBytes=" << state.getSize() << std::endl;
    }
    std::cout << "Audited " << plugins << " VST3s, " << programs << " programs; " << failures << " failures\n";
    return plugins > 0 && failures == 0 ? 0 : 1;
}
