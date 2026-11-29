#include "Resonator.h"
#include "ResonatorEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout ResonatorProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "material", 1 }, "Material",
            StringArray { "String", "Tube", "Plate", "Bell" }, 0));
        result.add (std::make_unique<AudioParameterInt> (
            ParameterID { "root", 1 }, "Root Note", 24, 84, 45));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "chord", 1 }, "Idle Harmony",
            StringArray { "Unison", "Fifth", "Major", "Minor", "Suspended", "Octaves", "Cluster" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "decay", 1 }, "Decay",
            NormalisableRange<float> (0.10f, 20.0f, 0.001f, 0.32f), 3.8f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "damping", 1 }, "High Mode Damping",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.46f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "brightness", 1 }, "Brightness",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.62f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "inharmonic", 1 }, "Inharmonicity",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.12f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "coupling", 1 }, "Body Coupling",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.18f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "strike", 1 }, "Transient Exciter",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.28f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "body", 1 }, "Body Size",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.50f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "drive", 1 }, "Exciter Drive",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.12f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stereo", 1 }, "Stereo Spread",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.55f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "pluck", 1 }, "MIDI Pluck",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.65f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18.0f, 6.0f, 0.1f), -2.0f));
        return result;
    }

    ResonatorProcessor::ResonatorProcessor()
        : PluginBase ("Dish Soap Resonator", layout(), Kind::effectWithMidi)
    {
        materialParam = apvts.getRawParameterValue ("material");
        rootParam = apvts.getRawParameterValue ("root");
        chordParam = apvts.getRawParameterValue ("chord");
        decayParam = apvts.getRawParameterValue ("decay");
        dampingParam = apvts.getRawParameterValue ("damping");
        brightnessParam = apvts.getRawParameterValue ("brightness");
        inharmonicParam = apvts.getRawParameterValue ("inharmonic");
        couplingParam = apvts.getRawParameterValue ("coupling");
        strikeParam = apvts.getRawParameterValue ("strike");
        bodyParam = apvts.getRawParameterValue ("body");
        driveParam = apvts.getRawParameterValue ("drive");
        stereoParam = apvts.getRawParameterValue ("stereo");
        pluckParam = apvts.getRawParameterValue ("pluck");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");
        tailSeconds = 20.0f;

        auto p = [] (const char* name, float material, float root, float chord,
                     float decay, float damping, float brightness, float inharmonic,
                     float coupling, float strike, float body, float drive,
                     float stereo, float pluck, float mix, float output)
        {
            return FactoryPreset { name, {
                { "material", material }, { "root", root }, { "chord", chord },
                { "decay", decay }, { "damping", damping }, { "brightness", brightness },
                { "inharmonic", inharmonic }, { "coupling", coupling }, { "strike", strike },
                { "body", body }, { "drive", drive }, { "stereo", stereo },
                { "pluck", pluck }, { "mix", mix }, { "output", output }
            } };
        };

        factoryPresets = {
            p ("Init",              0, 45, 1,  3.8f, .46f, .62f, .12f, .18f, .28f, .50f, .12f, .55f, .35f, .65f, -9.0f),
            p ("Silk Strings",      0, 45, 5,  4.6f, .58f, .52f, .04f, .12f, .18f, .62f, .06f, .70f, .28f, .72f, -8.0f),
            p ("Picked Wire",       0, 40, 1,  1.4f, .28f, .88f, .08f, .18f, .82f, .42f, .28f, .45f, .72f, .78f, -7.0f),
            p ("Cello Body",        0, 36, 2,  5.8f, .72f, .38f, .06f, .48f, .36f, .76f, .18f, .62f, .42f, .76f, -5.3f),
            p ("Harmonic Harp",     0, 52, 4,  7.2f, .38f, .82f, .14f, .26f, .64f, .34f, .12f, .94f, .68f, .50f,  6.0f),
            p ("Wooden Tube",       1, 43, 1,  3.2f, .62f, .46f, .04f, .34f, .42f, .68f, .16f, .38f, .36f, .74f, -5.6f),
            p ("Air Column",        1, 48, 4,  5.4f, .44f, .68f, .12f, .22f, .20f, .56f, .08f, .76f, .40f, .80f,  0.0f),
            p ("PVC Choir",         1, 38, 2,  8.0f, .54f, .58f, .26f, .52f, .32f, .72f, .18f, .88f, .50f, .86f, -7.8f),
            p ("Sub Pipe",          1, 28, 5,  6.5f, .76f, .26f, .02f, .38f, .26f, .92f, .22f, .42f, .56f, .82f, -7.8f),
            p ("Brass Tunnel",      1, 41, 1,  4.2f, .30f, .86f, .18f, .58f, .52f, .48f, .46f, .70f, .54f, .88f, -7.0f),
            p ("Small Plate",       2, 55, 0,  2.2f, .48f, .72f, .34f, .44f, .72f, .26f, .18f, .84f, .46f, .50f,  6.0f),
            p ("Steel Halo",        2, 57, 5,  8.5f, .28f, .92f, .52f, .62f, .54f, .46f, .22f, 1.0f, .62f, .50f,  2.0f),
            p ("Dark Plate",        2, 38, 3,  6.8f, .82f, .34f, .38f, .56f, .30f, .82f, .26f, .72f, .44f, .84f, -9.5f),
            p ("Kitchen Lid",       2, 62, 6,  1.1f, .20f, 1.0f, .72f, .38f, .94f, .18f, .52f, .92f, .76f, .30f,  6.0f),
            p ("Temple Bell",       3, 57, 1, 10.0f, .26f, .86f, .72f, .48f, .70f, .48f, .18f, .88f, .72f, .50f,  3.0f),
            p ("Glass Chimes",      3, 69, 5,  6.2f, .42f, .94f, .88f, .24f, .82f, .24f, .10f, 1.0f, .84f, .10f,  6.0f),
            p ("Bronze Cloud",      3, 45, 2, 14.0f, .48f, .72f, .66f, .68f, .44f, .64f, .30f, .94f, .58f, .90f, -3.0f),
            p ("Ceramic Drops",     3, 64, 6,  3.6f, .34f, .82f, .92f, .32f, .90f, .30f, .14f, .96f, .90f, .10f,  6.0f),
            p ("Drum Harmonizer",   0, 43, 2,  2.8f, .46f, .70f, .10f, .24f, .88f, .46f, .34f, .68f, .48f, .68f, -5.4f),
            p ("Vocal Cathedral",   1, 48, 3, 12.0f, .64f, .48f, .22f, .72f, .16f, .74f, .12f, .92f, .34f, .88f, -1.5f),
            p ("Percussion Garden", 2, 50, 4,  4.8f, .38f, .78f, .58f, .56f, .92f, .36f, .26f, 1.0f, .72f, .50f,  6.0f),
            p ("Frozen Monument",   2, 31, 5, 20.0f, .76f, .42f, .46f, .82f, .38f, .88f, .36f, .86f, .64f, .94f, -8.2f),
            p ("Alien Alloy",       3, 35, 6, 11.0f, .18f, 1.0f, 1.0f, .88f, .76f, .12f, .62f, 1.0f, .88f, .96f, -2.5f),
            p ("Resonance Engine",  1, 24, 6, 20.0f, .0f, 1.0f, .82f, 1.0f, 1.0f, 1.0f, .90f, 1.0f, 1.0f, 1.0f, -3.5f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    std::array<int, 3> ResonatorProcessor::chordIntervals (int chord) noexcept
    {
        constexpr std::array<std::array<int, 3>, 7> intervals {{
            {{ 0, 0, 0 }}, {{ 0, 7, 12 }}, {{ 0, 4, 7 }}, {{ 0, 3, 7 }},
            {{ 0, 5, 7 }}, {{ 0, 12, 24 }}, {{ 0, 1, 7 }}
        }};
        return intervals[(size_t) juce::jlimit (0, 6, chord)];
    }

    float ResonatorProcessor::protect (float sample) noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= 0.98f) return sample;
        return std::copysign (0.98f + 0.02f * (1.0f - std::exp (-(magnitude - 0.98f) * 4.0f)), sample);
    }

    void ResonatorProcessor::resetVoice (Voice& voice) noexcept
    {
        voice = {};
        voice.note = -1;
    }

    void ResonatorProcessor::configureDefaultVoices (int root, int chord) noexcept
    {
        const auto intervals = chordIntervals (chord);
        for (auto& voice : voices) resetVoice (voice);
        for (int index = 0; index < 3; ++index)
        {
            auto& voice = voices[(size_t) index];
            voice.note = juce::jlimit (0, 127, root + intervals[(size_t) index]);
            voice.defaultVoice = true;
            voice.velocity = index == 0 ? 1.0f : 0.78f;
            voice.gain = voice.target = index == 0 || intervals[(size_t) index] != 0 ? 1.0f : 0.0f;
            voice.pan = (float) (index - 1) * 0.52f;
            voice.age = voiceAge++;
        }
        lastDefaultRoot = root;
        lastDefaultChord = chord;
    }

    void ResonatorProcessor::updateVoiceTuning (
        Voice& voice, int material, float decay, float damping,
        float brightness, float inharmonicity, float coupling, float body) noexcept
    {
        if (voice.note < 0) return;
        constexpr std::array<std::array<float, modeCount>, 4> ratios {{
            {{ 1, 2, 3, 4, 5, 6, 7, 8 }},
            {{ 1, 3, 5, 7, 9, 11, 13, 15 }},
            {{ 1, 1.59f, 2.14f, 2.30f, 2.65f, 2.92f, 3.16f, 3.50f }},
            {{ 1, 2.01f, 2.70f, 3.90f, 5.40f, 6.80f, 8.20f, 9.70f }}
        }};
        constexpr std::array<float, 4> materialDecay { 1.0f, 0.86f, 1.18f, 1.34f };
        constexpr std::array<float, 4> inharmonicScale { 0.10f, 0.18f, 0.75f, 1.0f };
        material = juce::jlimit (0, 3, material);
        // Root Note (or the MIDI note) is the pitch. Body Size voices the bank the
        // way a bigger or smaller body radiates, fuller or thinner upper modes,
        // instead of transposing it by up to 3 semitones.
        const float rootHz = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note);
        const float bodyTilt = (0.5f - body) * 0.5f;
        for (int mode = 0; mode < modeCount; ++mode)
        {
            const float order = (float) mode;
            float ratio = ratios[(size_t) material][(size_t) mode];
            ratio *= 1.0f + inharmonicity * inharmonicScale[(size_t) material]
                * order * order * 0.0065f;
            const float frequency = juce::jlimit (18.0f, (float) sr * 0.44f, rootHz * ratio);
            const float modeDecay = juce::jlimit (0.05f, 20.0f,
                decay * materialDecay[(size_t) material]
                * std::pow (juce::jmax (1.0f, ratio), -damping * 0.72f));
            const double omega = juce::MathConstants<double>::twoPi * frequency / sr;
            const float radius = std::exp (-1.0f / (modeDecay * (float) sr));
            const float weight = std::pow (0.22f + brightness * 0.83f, order * 0.42f)
                / std::sqrt ((float) modeCount);
            auto& state = voice.modes[(size_t) mode];
            state.inputGain = std::sqrt (juce::jmax (1.0e-7f, 1.0f - radius * radius)) * 0.42f;
            state.weight = weight * std::pow (ratio, bodyTilt);
            // Body Coupling drains each mode into the body. It used to feed the voice's
            // own output back into its exciter through a one-pole lag, which damped the
            // modes but also pulled them flat (by semitones on low notes). This is the
            // damping half of that loop's effect on its own: the decay stays, the pitch holds.
            constexpr double lag = 0.92;
            const double loss = coupling * 0.10 * state.inputGain * weight * (1.0 - lag) * lag
                / (2.0 * (1.0 + lag * lag - 2.0 * lag * std::cos (omega)));
            const double damped = radius * (1.0 - loss);
            state.a1 = 2.0 * damped * std::cos (omega);
            state.r2 = damped * damped;
        }
    }

    bool ResonatorProcessor::hasMidiNotes() const noexcept
    {
        for (const auto& voice : voices)
            if (! voice.defaultVoice && voice.note >= 0
                && (voice.keyDown || voice.sustained || voice.gain > 0.001f))
                return true;
        return false;
    }

    void ResonatorProcessor::noteOn (int note, float velocity, float pluck) noexcept
    {
        if (! midiMode)
        {
            for (auto& voice : voices) voice.target = 0.0f;
            midiMode = true;
        }
        Voice* selected = nullptr;
        for (auto& voice : voices)
            if (! voice.defaultVoice && voice.note == note)
                selected = &voice;
        if (selected == nullptr)
            selected = &*std::min_element (voices.begin(), voices.end(), [] (const Voice& a, const Voice& b)
            {
                if (a.target == 0.0f && b.target != 0.0f) return true;
                if (a.target != 0.0f && b.target == 0.0f) return false;
                return a.gain < b.gain || (std::abs (a.gain - b.gain) < 1.0e-9f && a.age < b.age);
            });
        resetVoice (*selected);
        selected->note = juce::jlimit (0, 127, note);
        selected->velocity = juce::jlimit (0.0f, 1.0f, velocity);
        selected->target = 1.0f;
        selected->keyDown = true;
        selected->pluckImpulse = selected->velocity * pluck;
        selected->pan = ((float) ((note * 37) % 101) / 50.0f - 1.0f) * 0.72f;
        selected->age = voiceAge++;
    }

    void ResonatorProcessor::noteOff (int note) noexcept
    {
        for (auto& voice : voices)
            if (! voice.defaultVoice && voice.note == note)
            {
                voice.keyDown = false;
                voice.sustained = sustainDown;
                if (! sustainDown) voice.target = 0.0f;
            }
    }

    void ResonatorProcessor::sustainChanged (bool down) noexcept
    {
        sustainDown = down;
        if (! down)
            for (auto& voice : voices)
                if (! voice.defaultVoice && voice.sustained && ! voice.keyDown)
                {
                    voice.sustained = false;
                    voice.target = 0.0f;
                }
    }

    void ResonatorProcessor::allNotesOff() noexcept
    {
        sustainDown = false;
        for (auto& voice : voices)
            if (! voice.defaultVoice)
            {
                voice.keyDown = voice.sustained = false;
                voice.target = 0.0f;
            }
    }

    void ResonatorProcessor::restoreDefaultsIfIdle() noexcept
    {
        if (midiMode && ! hasMidiNotes())
        {
            midiMode = false;
            configureDefaultVoices ((int) std::round (rootParam->load()),
                                    (int) std::round (chordParam->load()));
        }
    }

    void ResonatorProcessor::resetSmoother (
        juce::SmoothedValue<float>& smoother, float value, double seconds)
    {
        smoother.reset (sr, seconds);
        smoother.setCurrentAndTargetValue (value);
    }

    void ResonatorProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = juce::jmax (8000.0, sampleRate);
        previousInput.fill (0.0f);
        dcInput.fill (0.0f);
        dcOutput.fill (0.0f);
        voiceAge = 1;
        sustainDown = midiMode = false;
        coefficientCountdown = 0;
        configureDefaultVoices ((int) std::round (rootParam->load()),
                                (int) std::round (chordParam->load()));
        resetSmoother (decaySmooth, decayParam->load(), 0.04);
        resetSmoother (dampingSmooth, dampingParam->load(), 0.04);
        resetSmoother (brightnessSmooth, brightnessParam->load(), 0.04);
        resetSmoother (inharmonicSmooth, inharmonicParam->load(), 0.04);
        resetSmoother (couplingSmooth, couplingParam->load(), 0.04);
        resetSmoother (strikeSmooth, strikeParam->load(), 0.025);
        resetSmoother (bodySmooth, bodyParam->load(), 0.04);
        resetSmoother (driveSmooth, driveParam->load(), 0.02);
        resetSmoother (stereoSmooth, stereoParam->load(), 0.04);
        resetSmoother (pluckSmooth, pluckParam->load(), 0.025);
        resetSmoother (mixSmooth, mixParam->load(), 0.02);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), 0.02);
        for (auto& energy : uiModeEnergy) energy.store (0.0f, std::memory_order_relaxed);
    }

    void ResonatorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        auto main = getBusBuffer (buffer, false, 0);
        const int channels = juce::jmin (2, main.getNumChannels());
        if (channels == 0) return;

        decaySmooth.setTargetValue (decayParam->load());
        dampingSmooth.setTargetValue (dampingParam->load());
        brightnessSmooth.setTargetValue (brightnessParam->load());
        inharmonicSmooth.setTargetValue (inharmonicParam->load());
        couplingSmooth.setTargetValue (couplingParam->load());
        strikeSmooth.setTargetValue (strikeParam->load());
        bodySmooth.setTargetValue (bodyParam->load());
        driveSmooth.setTargetValue (driveParam->load());
        stereoSmooth.setTargetValue (stereoParam->load());
        pluckSmooth.setTargetValue (pluckParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        const int material = juce::jlimit (0, 3, (int) std::round (materialParam->load()));
        const int root = juce::jlimit (24, 84, (int) std::round (rootParam->load()));
        const int chord = juce::jlimit (0, 6, (int) std::round (chordParam->load()));
        if (! midiMode && (root != lastDefaultRoot || chord != lastDefaultChord))
            configureDefaultVoices (root, chord);

        struct Event { int position = 0, note = 0, type = 0; float value = 0.0f; };
        std::array<Event, 128> events {};
        int eventCount = 0;
        for (const auto metadata : midi)
        {
            if (eventCount >= (int) events.size()) break;
            const auto message = metadata.getMessage();
            if (message.isNoteOn())
                events[(size_t) eventCount++] = { metadata.samplePosition, message.getNoteNumber(), 1,
                                                   message.getFloatVelocity() };
            else if (message.isNoteOff())
                events[(size_t) eventCount++] = { metadata.samplePosition, message.getNoteNumber(), 2, 0.0f };
            else if (message.isSustainPedalOn())
                events[(size_t) eventCount++] = { metadata.samplePosition, 0, 3, 1.0f };
            else if (message.isSustainPedalOff())
                events[(size_t) eventCount++] = { metadata.samplePosition, 0, 3, 0.0f };
            else if (message.isAllNotesOff() || message.isAllSoundOff())
                events[(size_t) eventCount++] = { metadata.samplePosition, 0, 4, 0.0f };
        }

        int eventIndex = 0;
        std::array<float, modeCount> modePeaks {};
        float inputPeak = 0.0f;
        float outputPeak = 0.0f;
        float currentDecay = decaySmooth.getCurrentValue();
        float currentDamping = dampingSmooth.getCurrentValue();
        float currentBrightness = brightnessSmooth.getCurrentValue();
        float currentInharmonic = inharmonicSmooth.getCurrentValue();
        float currentCoupling = couplingSmooth.getCurrentValue();
        float currentBody = bodySmooth.getCurrentValue();
        const float attackStep = 1.0f - std::exp (-1.0f / (0.010f * (float) sr));
        const float releaseStep = 1.0f - std::exp (-1.0f / (0.240f * (float) sr));
        const float dcCoefficient = std::exp (-2.0f * juce::MathConstants<float>::pi * 7.0f / (float) sr);

        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            const float pluck = pluckSmooth.getNextValue();
            while (eventIndex < eventCount && events[(size_t) eventIndex].position <= sample)
            {
                const auto& event = events[(size_t) eventIndex++];
                if (event.type == 1)
                {
                    noteOn (event.note, event.value, pluck);
                    // A new voice has no modes until it is tuned. Tune it on this
                    // sample, or its pluck dies away before the bank can ring.
                    coefficientCountdown = 0;
                }
                else if (event.type == 2) noteOff (event.note);
                else if (event.type == 3) sustainChanged (event.value > 0.5f);
                else allNotesOff();
            }

            currentDecay = decaySmooth.getNextValue();
            currentDamping = dampingSmooth.getNextValue();
            currentBrightness = brightnessSmooth.getNextValue();
            currentInharmonic = inharmonicSmooth.getNextValue();
            currentCoupling = couplingSmooth.getNextValue();
            const float strike = strikeSmooth.getNextValue();
            currentBody = bodySmooth.getNextValue();
            const float drive = driveSmooth.getNextValue();
            const float stereo = stereoSmooth.getNextValue();
            const float mix = mixSmooth.getNextValue();
            const float output = outputSmooth.getNextValue();
            if (coefficientCountdown-- <= 0)
            {
                coefficientCountdown = 15;
                for (auto& voice : voices)
                    if (voice.note >= 0 && (voice.gain > 0.0001f || voice.target > 0.0f))
                        updateVoiceTuning (voice, material, currentDecay, currentDamping,
                                           currentBrightness, currentInharmonic,
                                           currentCoupling, currentBody);
            }

            std::array<float, 2> excitation {};
            std::array<float, 2> dry {};
            for (int channel = 0; channel < channels; ++channel)
            {
                dry[(size_t) channel] = main.getSample (channel, sample);
                inputPeak = juce::jmax (inputPeak, std::abs (dry[(size_t) channel]));
                const float gain = 1.0f + drive * 6.0f;
                const float driven = std::tanh (dry[(size_t) channel] * gain)
                    / (0.84f + gain * 0.16f);
                const float transient = (driven - previousInput[(size_t) channel]) * 2.2f;
                previousInput[(size_t) channel] = driven;
                excitation[(size_t) channel] = juce::jmap (strike, driven, transient);
            }
            if (channels == 1) { dry[1] = dry[0]; excitation[1] = excitation[0]; }

            std::array<float, 2> wet {};
            int audibleVoices = 0;
            for (auto& voice : voices)
            {
                const float gainStep = voice.target > voice.gain ? attackStep : releaseStep;
                voice.gain += (voice.target - voice.gain) * gainStep;
                if (voice.gain < 0.0001f && voice.target == 0.0f)
                {
                    if (! voice.defaultVoice) resetVoice (voice);
                    continue;
                }
                ++audibleVoices;
                const float pan = voice.pan * stereo;
                const std::array<float, 2> panGain {
                    std::sqrt (0.5f * (1.0f - pan)), std::sqrt (0.5f * (1.0f + pan))
                };
                for (int channel = 0; channel < channels; ++channel)
                {
                    const float voiceExcitation = excitation[(size_t) channel]
                        + voice.pluckImpulse * (channel == 0 ? 1.0f : 0.92f);
                    float voiceOutput = 0.0f;
                    for (int mode = 0; mode < modeCount; ++mode)
                    {
                        auto& state = voice.modes[(size_t) mode];
                        float value = (float) (state.inputGain * voiceExcitation
                            + state.a1 * state.y1[(size_t) channel]
                            - state.r2 * state.y2[(size_t) channel]);
                        if (! std::isfinite (value)) value = 0.0f;
                        value = juce::jlimit (-8.0f, 8.0f, value);
                        state.y2[(size_t) channel] = state.y1[(size_t) channel];
                        state.y1[(size_t) channel] = value;
                        voiceOutput += value * state.weight;
                        modePeaks[(size_t) mode] = juce::jmax (
                            modePeaks[(size_t) mode], std::abs (value * state.weight * voice.gain));
                    }
                    wet[(size_t) channel] += voiceOutput * voice.gain * voice.velocity
                        * panGain[(size_t) channel];
                }
                voice.pluckImpulse *= 0.12f;
            }

            const float normalise = audibleVoices > 1 ? 1.0f / std::sqrt ((float) audibleVoices) : 1.0f;
            for (int channel = 0; channel < channels; ++channel)
            {
                wet[(size_t) channel] *= normalise;
                const float dcBlocked = wet[(size_t) channel] - dcInput[(size_t) channel]
                    + dcCoefficient * dcOutput[(size_t) channel];
                dcInput[(size_t) channel] = wet[(size_t) channel];
                dcOutput[(size_t) channel] = dcBlocked;
                // Modal banks can build very large narrow-band peaks when the input happens
                // to sit exactly on a mode.  A gentle body-bus saturation keeps that musical
                // bloom while avoiding the level jump of a hard limiter.  Equal-power blend
                // preserves useful source level through the creative end of the mix control.
                const float boundedWet = std::tanh (dcBlocked * 1.8f) * 0.48f;
                const float dryGain = std::sqrt (juce::jmax (0.0f, 1.0f - mix));
                const float wetGain = std::sqrt (juce::jmax (0.0f, mix));
                const float result = protect ((dry[(size_t) channel] * dryGain
                                               + boundedWet * wetGain) * output);
                main.setSample (channel, sample, result);
                outputPeak = juce::jmax (outputPeak, std::abs (result));
            }
            restoreDefaultsIfIdle();
        }

        int activeVoices = 0;
        float rootHz = (float) juce::MidiMessage::getMidiNoteInHertz (root);
        for (const auto& voice : voices)
            if (voice.note >= 0 && voice.gain > 0.001f)
            {
                ++activeVoices;
                if (midiMode && ! voice.defaultVoice)
                    rootHz = (float) juce::MidiMessage::getMidiNoteInHertz (voice.note);
            }
        for (int mode = 0; mode < modeCount; ++mode)
        {
            const float old = uiModeEnergy[(size_t) mode].load (std::memory_order_relaxed);
            uiModeEnergy[(size_t) mode].store (juce::jmax (modePeaks[(size_t) mode], old * 0.84f),
                                                       std::memory_order_relaxed);
        }
        uiRootHz.store (rootHz, std::memory_order_relaxed);
        uiActiveVoices.store (activeVoices, std::memory_order_relaxed);
        uiMidiActive.store (midiMode, std::memory_order_relaxed);
        const float oldInput = uiInputLevel.load (std::memory_order_relaxed);
        const float oldOutput = uiOutputLevel.load (std::memory_order_relaxed);
        uiInputLevel.store (juce::jmax (inputPeak, oldInput * 0.84f), std::memory_order_relaxed);
        uiOutputLevel.store (juce::jmax (outputPeak, oldOutput * 0.84f), std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* ResonatorProcessor::createEditor()
    {
        return new ResonatorEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ResonatorProcessor();
}
#endif
