#include "Vocoder.h"
#include "VocoderEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout VocoderProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "source", 1 }, "Carrier", StringArray { "Internal", "Sidechain" }, 0));
        l.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "bands", 1 }, "Bands", StringArray { "8", "12", "16", "24" }, 2));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "low", 1 }, "Low Band",
            NormalisableRange<float> (60.0f, 500.0f, 1.0f, 0.4f), 100.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "high", 1 }, "High Band",
            NormalisableRange<float> (3000.0f, 16000.0f, 1.0f, 0.4f), 8000.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "attack", 1 }, "Attack",
            NormalisableRange<float> (0.5f, 100.0f, 0.1f, 0.35f), 8.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "release", 1 }, "Release",
            NormalisableRange<float> (10.0f, 600.0f, 1.0f, 0.4f), 120.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "formant", 1 }, "Formant",
            NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "bandwidth", 1 }, "Band Focus",
            NormalisableRange<float> (0.5f, 2.0f, 0.01f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "tilt", 1 }, "Spectral Tilt",
            NormalisableRange<float> (-6.0f, 6.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "consonants", 1 }, "Consonants",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.22f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "sensitivity", 1 }, "Sensitivity",
            NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 6.0f));
        l.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "wave", 1 }, "Carrier Wave", StringArray { "Saw", "Pulse", "Blend" }, 2));
        l.add (std::make_unique<AudioParameterInt> (
            ParameterID { "pitch", 1 }, "Drone Note", 24, 72, 45));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "noise", 1 }, "Carrier Noise",
            NormalisableRange<float> (0.0f, 0.5f, 0.001f), 0.04f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stereo", 1 }, "Stereo Width",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.45f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));
        return l;
    }

    VocoderProcessor::VocoderProcessor()
        : PluginBase ("Dish Soap Vocoder", layout(), Kind::effectWithMidi, true)
    {
        sourceP = apvts.getRawParameterValue ("source");
        bandsP = apvts.getRawParameterValue ("bands");
        lowP = apvts.getRawParameterValue ("low");
        highP = apvts.getRawParameterValue ("high");
        attackP = apvts.getRawParameterValue ("attack");
        releaseP = apvts.getRawParameterValue ("release");
        formantP = apvts.getRawParameterValue ("formant");
        bandwidthP = apvts.getRawParameterValue ("bandwidth");
        tiltP = apvts.getRawParameterValue ("tilt");
        consonantsP = apvts.getRawParameterValue ("consonants");
        sensitivityP = apvts.getRawParameterValue ("sensitivity");
        waveP = apvts.getRawParameterValue ("wave");
        pitchP = apvts.getRawParameterValue ("pitch");
        noiseP = apvts.getRawParameterValue ("noise");
        stereoP = apvts.getRawParameterValue ("stereo");
        mixP = apvts.getRawParameterValue ("mix");
        outputP = apvts.getRawParameterValue ("output");

        factoryPresets = {
            { "Classic Robot", { { "bands", 2 }, { "attack", 5 }, { "release", 100 }, { "bandwidth", 1.05f }, { "pitch", 45 }, { "wave", 2 }, { "consonants", 0.18f }, { "sensitivity", 8 } } },
            { "Wide Choir", { { "bands", 3 }, { "attack", 16 }, { "release", 260 }, { "formant", 2.4f }, { "bandwidth", 1.35f }, { "stereo", 0.9f }, { "noise", 0.02f }, { "pitch", 48 } } },
            { "Deep Machine", { { "bands", 2 }, { "low", 70 }, { "high", 6200 }, { "formant", -5.0f }, { "tilt", -2.5f }, { "pitch", 33 }, { "wave", 0 }, { "sensitivity", 10 }, { "output", 2 } } },
            { "Bright Talkbox", { { "bands", 3 }, { "attack", 2 }, { "release", 75 }, { "formant", 3.0f }, { "tilt", 3.2f }, { "consonants", 0.36f }, { "bandwidth", 1.45f }, { "sensitivity", 9 } } },
            { "Whisper Synth", { { "bands", 2 }, { "attack", 1 }, { "release", 180 }, { "wave", 1 }, { "noise", 0.38f }, { "consonants", 0.62f }, { "stereo", 0.75f }, { "sensitivity", 12 } } },
            { "Telephone Bot", { { "bands", 1 }, { "low", 260 }, { "high", 3900 }, { "attack", 3 }, { "release", 85 }, { "bandwidth", 1.55f }, { "tilt", 1.8f }, { "consonants", 0.28f }, { "pitch", 52 } } },
            { "External Chords", { { "source", 1 }, { "bands", 3 }, { "attack", 7 }, { "release", 170 }, { "bandwidth", 1.2f }, { "consonants", 0.25f }, { "sensitivity", 8 } } },
            { "External Air", { { "source", 1 }, { "bands", 3 }, { "attack", 1 }, { "release", 230 }, { "formant", 4 }, { "tilt", 4 }, { "consonants", 0.42f }, { "sensitivity", 12 } } },
            { "Parallel Voice", { { "bands", 2 }, { "attack", 10 }, { "release", 140 }, { "mix", 0.55f }, { "sensitivity", 7 } } },
            { "Init", {} }
        };
    }

    void VocoderProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        vocoder.prepare (sampleRate);
        inputFollower.prepare (sampleRate); inputFollower.setTimes (5.0f, 120.0f);
        carrierFollower.prepare (sampleRate); carrierFollower.setTimes (5.0f, 120.0f);
        wetFollower.prepare (sampleRate); wetFollower.setTimes (5.0f, 120.0f);
        consonantHp[0].makeHighpass (sampleRate, 4200.0f, 0.707f);
        consonantHp[1].makeHighpass (sampleRate, 4200.0f, 0.707f);
        for (auto& voice : voices)
        {
            voice.saw.setSampleRate (sampleRate); voice.pulse.setSampleRate (sampleRate);
            voice.note = -1; voice.gain = voice.target = 0.0f;
        }
        for (auto* oscillator : { &droneSawL, &droneSawR, &dronePulseL, &dronePulseR })
            oscillator->setSampleRate (sampleRate);
        heldNotes = 0; lastDroneNote = -1; lastDroneStereo = -1.0f; droneGain = 1.0f;
        mixSmooth.reset (sampleRate, 0.02); outputSmooth.reset (sampleRate, 0.02);
        sensitivitySmooth.reset (sampleRate, 0.02);
        mixSmooth.setCurrentAndTargetValue (mixP->load());
        outputSmooth.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputP->load()));
        sensitivitySmooth.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (sensitivityP->load()));
        for (auto& level : uiEnvelope) level.store (0.0f, std::memory_order_relaxed);
        for (auto& level : uiOutput) level.store (0.0f, std::memory_order_relaxed);
        for (auto& filter : meterFilters) filter.reset();
        for (auto& follower : meterFollowers) follower.prepare (sampleRate);
        meterBands = 0;      // set the meter's bands up again at the new rate
    }

    // Tunes the display's output meter to the vocoder's bands: the same
    // centres and sharpness as the analysis filters, and the same attack and
    // release as the voice envelopes, so the two sets of bars move alike.
    void VocoderProcessor::configureOutputMeter (int bands) noexcept
    {
        const float first = vocoder.centreHz (0), second = vocoder.centreHz (1);
        const float focus = bandwidthP->load(), attack = attackP->load(), release = releaseP->load();
        const auto same = [] (float a, float b) noexcept { return std::abs (a - b) < 1.0e-4f; };
        if (bands == meterBands && same (first, meterFirstHz) && same (second, meterSecondHz)
            && same (focus, meterFocus) && same (attack, meterAttack) && same (release, meterRelease))
            return;
        if (first <= 0.0f || second <= first)
            return;

        const float ratio = second / first;
        const float q = juce::jlimit (0.65f, 12.0f,
            std::sqrt (ratio) / std::max (0.05f, ratio - 1.0f) * juce::jlimit (0.5f, 2.0f, focus));
        for (int b = 0; b < displayBands; ++b)
        {
            if (b < bands)
            {
                meterFilters[(size_t) b].makeBandpass (sr, vocoder.centreHz (b), q);
                meterFollowers[(size_t) b].setTimes (attack, release);
            }
            else
            {
                meterFilters[(size_t) b].reset();
                meterFollowers[(size_t) b].reset();
            }
        }
        meterBands = bands; meterFirstHz = first; meterSecondHz = second;
        meterFocus = focus; meterAttack = attack; meterRelease = release;
    }

    void VocoderProcessor::noteOn (int note, float velocity) noexcept
    {
        for (auto& voice : voices)
            if (voice.note == note)
            {
                if (voice.target <= 0.0f)
                    ++heldNotes;
                voice.target = velocity; voice.velocity = velocity; voice.age = voiceAge++;
                return;
            }
        CarrierVoice* chosen = nullptr;
        for (auto& voice : voices)
            if (voice.note < 0 || (voice.target <= 0.0f && voice.gain < 0.001f))
            { chosen = &voice; break; }
        if (chosen == nullptr)
        {
            chosen = &*std::min_element (voices.begin(), voices.end(), [] (const auto& a, const auto& b)
            { return a.age < b.age; });
            if (chosen->target > 0.0f)
                heldNotes = std::max (0, heldNotes - 1);
        }
        const float hz = (float) juce::MidiMessage::getMidiNoteInHertz (note);
        chosen->saw.setFrequency (hz); chosen->pulse.setFrequency (hz);
        chosen->saw.reset(); chosen->pulse.reset();
        chosen->note = note; chosen->velocity = velocity; chosen->target = velocity;
        chosen->gain = 0.0f; chosen->pan = ((note % 7) / 3.0f - 1.0f) * 0.65f;
        chosen->age = voiceAge++;
        ++heldNotes;
    }

    void VocoderProcessor::noteOff (int note) noexcept
    {
        for (auto& voice : voices)
            if (voice.note == note && voice.target > 0.0f)
            {
                voice.target = 0.0f;
                heldNotes = std::max (0, heldNotes - 1);
            }
    }

    void VocoderProcessor::allNotesOff() noexcept
    {
        for (auto& voice : voices) voice.target = 0.0f;
        heldNotes = 0;
    }

    float VocoderProcessor::noise() noexcept
    {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return (float) (rng & 0xffffu) / 32767.5f - 1.0f;
    }

    std::array<float, 2> VocoderProcessor::renderCarrier (float waveBlend, float stereo) noexcept
    {
        float l = 0.0f, r = 0.0f, weight = 0.0f;
        const float voiceStep = 1.0f - std::exp (-1.0f / (0.004f * (float) sr));
        for (auto& voice : voices)
        {
            voice.gain += (voice.target - voice.gain) * voiceStep;
            if (voice.target == 0.0f && voice.gain < 0.0001f)
            { voice.gain = 0.0f; voice.note = -1; continue; }
            const float saw = voice.saw.next (dsp::Oscillator::Wave::saw);
            const float pulse = voice.pulse.next (dsp::Oscillator::Wave::square);
            const float sample = (saw + (pulse - saw) * waveBlend) * voice.gain;
            const float pan = voice.pan * stereo;
            l += sample * std::sqrt (0.5f * (1.0f - pan));
            r += sample * std::sqrt (0.5f * (1.0f + pan));
            weight += voice.gain;
        }

        const float droneStep = 1.0f - std::exp (-1.0f / (0.012f * (float) sr));
        droneGain += ((heldNotes <= 0 ? 1.0f : 0.0f) - droneGain) * droneStep;
        if (droneGain > 0.0001f)
        {
            const int note = (int) pitchP->load();
            if (note != lastDroneNote || std::abs (stereo - lastDroneStereo) > 1.0e-4f)
            {
                const float hz = (float) juce::MidiMessage::getMidiNoteInHertz (note);
                const float detune = std::pow (2.0f, 5.0f * stereo / 1200.0f);
                droneSawL.setFrequency (hz / detune); dronePulseL.setFrequency (hz / detune);
                droneSawR.setFrequency (hz * detune); dronePulseR.setFrequency (hz * detune);
                lastDroneNote = note;
                lastDroneStereo = stereo;
            }
            const float sawL = droneSawL.next (dsp::Oscillator::Wave::saw);
            const float sawR = droneSawR.next (dsp::Oscillator::Wave::saw);
            const float pulseL = dronePulseL.next (dsp::Oscillator::Wave::square);
            const float pulseR = dronePulseR.next (dsp::Oscillator::Wave::square);
            l += (sawL + (pulseL - sawL) * waveBlend) * 0.72f * droneGain;
            r += (sawR + (pulseR - sawR) * waveBlend) * 0.72f * droneGain;
            weight += 0.72f * droneGain;
        }
        const float normalise = weight > 1.0f ? 1.0f / std::sqrt (weight) : 1.0f;
        return { l * normalise, r * normalise };
    }

    void VocoderProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;
        auto main = getBusBuffer (buffer, true, 0);
        if (main.getNumChannels() <= 0) return;
        auto sidechain = getBusBuffer (buffer, true, 1);
        const bool wantsExternal = sourceP->load() > 0.5f;
        const bool hasExternal = wantsExternal && sidechain.getNumChannels() > 0;
        uiExternalSelected.store (wantsExternal, std::memory_order_relaxed);
        uiExternalCarrier.store (hasExternal, std::memory_order_relaxed);

        static constexpr int bandCounts[] { 8, 12, 16, 24 };
        const int bands = bandCounts[juce::jlimit (0, 3, (int) bandsP->load())];
        vocoder.configure (bands, lowP->load(), highP->load(), formantP->load(),
                           bandwidthP->load(), attackP->load(), releaseP->load(), tiltP->load());
        uiBands.store (bands, std::memory_order_relaxed);
        const bool metering = uiEditorsOpen.load (std::memory_order_relaxed) > 0;
        if (metering)
            configureOutputMeter (bands);
        const int meteredBands = metering ? juce::jmin (bands, meterBands) : 0;
        mixSmooth.setTargetValue (mixP->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputP->load()));
        sensitivitySmooth.setTargetValue (juce::Decibels::decibelsToGain (sensitivityP->load()));

        struct Event { int position = 0, note = 0; float velocity = 0.0f; int type = 0; };
        std::array<Event, 128> events {};
        int eventCount = 0;
        for (const auto metadata : midi)
        {
            if (eventCount >= (int) events.size()) break;
            const auto message = metadata.getMessage();
            if (message.isNoteOn())
                events[(size_t) eventCount++] = { metadata.samplePosition, message.getNoteNumber(), message.getFloatVelocity(), 1 };
            else if (message.isNoteOff())
                events[(size_t) eventCount++] = { metadata.samplePosition, message.getNoteNumber(), 0.0f, 2 };
            else if (message.isAllNotesOff() || message.isAllSoundOff())
                events[(size_t) eventCount++] = { metadata.samplePosition, 0, 0.0f, 3 };
        }

        int eventIndex = 0;
        float lastCarrier = 0.0f, lastWet = 0.0f;
        const int channels = juce::jmin (2, main.getNumChannels());
        const float wave = juce::jlimit (0, 2, (int) waveP->load()) == 0 ? 0.0f
                           : (juce::jlimit (0, 2, (int) waveP->load()) == 1 ? 1.0f : 0.5f);
        for (int n = 0; n < main.getNumSamples(); ++n)
        {
            while (eventIndex < eventCount && events[(size_t) eventIndex].position <= n)
            {
                const auto& event = events[(size_t) eventIndex++];
                if (event.type == 1) noteOn (event.note, event.velocity);
                else if (event.type == 2) noteOff (event.note);
                else allNotesOff();
            }

            const float dryL = main.getSample (0, n);
            const float dryR = channels > 1 ? main.getSample (1, n) : dryL;
            const float sensitivity = sensitivitySmooth.getNextValue();
            const float modL = dryL * sensitivity, modR = dryR * sensitivity;
            float carrierL = 0.0f, carrierR = 0.0f;
            if (hasExternal)
            {
                carrierL = sidechain.getSample (0, n);
                carrierR = sidechain.getNumChannels() > 1 ? sidechain.getSample (1, n) : carrierL;
            }
            else if (! wantsExternal)
            {
                const auto internal = renderCarrier (wave, stereoP->load());
                const float carrierNoise = noise() * noiseP->load();
                carrierL = internal[0] + carrierNoise;
                carrierR = internal[1] + carrierNoise;
            }

            auto wet = vocoder.process (modL, modR, carrierL, carrierR);
            const float consonants = consonantsP->load();
            wet.left += consonantHp[0].process (modL) * consonants;
            wet.right += consonantHp[1].process (modR) * consonants;
            const float mix = mixSmooth.getNextValue();
            const float gain = outputSmooth.getNextValue();
            const float outL = (dryL + (wet.left - dryL) * mix) * gain;
            const float outR = (dryR + (wet.right - dryR) * mix) * gain;
            main.setSample (0, n, outL);
            if (channels > 1) main.setSample (1, n, outR);

            // The display's measure of the output in each band (editor open only).
            if (meteredBands > 0)
            {
                const float heard = channels > 1 ? 0.5f * (outL + outR) : outL;
                for (int b = 0; b < meteredBands; ++b)
                    meterFollowers[(size_t) b].process (
                        std::abs (meterFilters[(size_t) b].process (heard)));
            }

            inputFollower.process (std::max (std::abs (modL), std::abs (modR)));
            lastCarrier = carrierFollower.process (std::max (std::abs (carrierL), std::abs (carrierR)));
            lastWet = wetFollower.process (std::max (std::abs (wet.left), std::abs (wet.right)));
        }

        for (int b = 0; b < displayBands; ++b)
        {
            const float env = b < bands ? vocoder.bandLevel (b) : 0.0f;
            uiEnvelope[(size_t) b].store (env, std::memory_order_relaxed);
            uiOutput[(size_t) b].store (b < meteredBands ? meterFollowers[(size_t) b].getEnvelope() : 0.0f,
                                        std::memory_order_relaxed);
        }
        uiModLevel.store (inputFollower.getEnvelope(), std::memory_order_relaxed);
        uiCarrierLevel.store (lastCarrier, std::memory_order_relaxed);
        uiWetLevel.store (lastWet, std::memory_order_relaxed);
        uiMidiActive.store (heldNotes > 0, std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* VocoderProcessor::createEditor()
    {
        return new VocoderEditor (*this);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::VocoderProcessor();
}
#endif
