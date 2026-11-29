#include "ParticleSampler.h"
#include "ParticleSamplerEditor.h"

#include <cmath>

namespace dishsoap
{
    namespace
    {
        constexpr float twoPi = juce::MathConstants<float>::twoPi;

        float nextNoise (std::uint32_t& state) noexcept
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return (float) (state & 0xffffu) / 32767.5f - 1.0f;
        }
    }

    ParticleSamplerProcessor::ParticleSamplerProcessor()
        : SamplerProcessor ("Particle Sampler", Kind::synthWithInput)
    {
        factoryPresets.clear();
        static constexpr std::array<const char*, 32> names {{
            "Init Particle Field", "Glass Orchard", "Soft Meteor", "Frozen Radio",
            "Tape Fireflies", "Violet Pollen", "Cloud Piano", "Orbiting Bells",
            "Dust Harp", "Reverse Aquarium", "Small Machines", "Lunar Choir",
            "Amber Static", "Slow Constellation", "Broken Music Box", "Breathing Wire",
            "Rain on Mars", "Magnetic Petals", "Hollow Photons", "Submerged Signals",
            "Ice Swarm", "Cassette Nebula", "Grain Cathedral", "Pixel Lanterns",
            "Velvet Debris", "Silver Insects", "Moonlit Motor", "Particle Bass",
            "Wide Aurora", "Sleep Transmission", "Infinite Garden", "Last Small Star"
        }};
        // Recalibrated for the Root-tuned sources: every program renders the
        // ParticleSamplerAuditionRender --all-presets phrase at -34 dBFS RMS.
        static constexpr std::array<float, 32> calibratedGain {{
            -16.7f, -16.5f, -4.2f, -16.1f, -14.7f, -8.3f, -18.4f, -6.1f,
            -8.8f, -16.1f, -15.8f, -15.6f, -9.6f, -11.9f, -18.3f, -16.9f,
            -7.9f, -12.5f, -13.0f, -12.9f, -18.7f, -13.6f, -15.2f, -14.5f,
            -12.0f, -20.7f, -15.0f, -6.6f, -16.2f, -13.2f, -15.7f, -16.6f
        }};
        for (int program = 0; program < 32; ++program)
        {
            const float v = (float) ((program * 37 + 19) % 101) / 100.0f;
            const int family = program % 5;
            // Particle Bass keeps a low source: Root C2, so it plays at the
            // source's own rate in the bass register. installGeneratedSource
            // pitches each source to this Root.
            const float root = program == 27 ? 36.0f : 48.0f;
            factoryPresets.push_back ({ names[(size_t) program], {
                {"root",root},{"granular",1.0f},{"grainfreeze",program % 4 == 0 ? 0.0f : 1.0f},
                {"grainsize",18.0f + v * (family == 2 ? 300.0f : 170.0f)},
                {"graindensity",8.0f + v * 54.0f},{"grainpos",.06f + v * .88f},
                {"grainspray",.025f + v * (family == 3 ? .82f : .38f)},
                {"grainpitch",family == 4 ? 6.0f + v * 12.0f : v * 2.4f},
                {"grainspread",.35f + v * .64f},{"loop",1.0f},{"xfade",.16f},
                {"reverse",program % 9 == 0 ? 1.0f : 0.0f},{"att",.008f + v * (family == 2 ? 1.5f : .32f)},
                {"dec",.3f + v * 1.2f},{"sus",.58f + v * .4f},{"rel",.35f + v * 2.8f},
                {"velsens",.42f + v * .5f},{"filteron",1.0f},{"filtertype",0.0f},
                {"cutoff",900.0f + v * 10500.0f},{"reso",.05f + v * .42f},
                {"fenvamt",-.5f + v * 1.8f},{"lforate",.08f + v * 2.1f},
                {"lfo1shape",(float)(program % 5)},{"lfo2shape",(float)((program + 2) % 5)},
                {"lfo2rate",.025f + v * .52f},{"mod1src",1.0f},{"mod1dst",5.0f},
                {"mod1amt",.12f + v * .58f},{"mod2src",2.0f},{"mod2dst",3.0f},
                {"mod2amt",.08f + v * .48f},{"gain",calibratedGain[(size_t) program]}
            }, "particle:" + juce::String (program) });
        }
        jassert (validateFactoryPrograms().wasOk());
        setCurrentProgram (0);
    }

    void ParticleSamplerProcessor::installGeneratedSource (int seed)
    {
        // The program has already set Root; pitch the source to it so a written
        // note sounds at its own pitch. The old family bases (not tuned to
        // anything) now only set the slow source motion, which keeps its rate.
        const double rootHz = juce::MidiMessage::getMidiNoteInHertz (
            juce::roundToInt (apvts.getRawParameterValue ("root")->load()));
        // About 1 s holding a whole number of root periods, so the loop seam
        // stays continuous as it was with the old whole-Hz bases.
        const int length = juce::roundToInt (std::round (rootHz) * 48000.0 / rootHz);
        auto audio = std::make_shared<juce::AudioBuffer<float>> (2, length);
        std::uint32_t random = 0x6d2b79f5u ^ (std::uint32_t) seed * 0x9e3779b9u;
        const int family = seed % 5;
        const float motionBase = (float) std::array<int, 5> {{ 55, 73, 91, 109, 44 }}[(size_t) family];
        // Family 4's half-rate sine is its fundamental, so that one sits on Root.
        const float base = (float) (family == 4 ? 2.0 * rootHz : rootHz);
        float dustLow = 0.0f;
        for (int sample = 0; sample < length; ++sample)
        {
            const float time = (float) sample / 48000.0f;
            const float phase = twoPi * base * time;
            const float motion = twoPi * motionBase * time;
            const float noise = nextNoise (random);
            dustLow += (noise - dustLow) * (.012f + .018f * (float) family);
            float value = 0.0f;
            if (family == 0)
                value = std::sin (phase) * .48f + std::sin (phase * 2.01f + .7f) * .19f
                      + std::sin (phase * 5.0f + std::sin (motion * .013f) * 2.4f) * .12f;
            else if (family == 1)
                for (int harmonic = 1; harmonic <= 9; ++harmonic)
                    value += std::sin (phase * (float) harmonic + (float) harmonic * .21f)
                           * (.34f / (float) harmonic);
            else if (family == 2)
                value = dustLow * 1.9f + std::sin (phase) * .18f
                      + std::sin (phase * 1.502f) * .10f;
            else if (family == 3)
                value = std::sin (phase + std::sin (phase * 2.0f) * 3.2f) * .36f
                      + std::sin (phase * 7.0f) * .08f + dustLow * .42f;
            else
                value = std::tanh ((std::sin (phase) + std::sin (phase * .5f) * .55f) * 1.4f)
                      * .38f + dustLow * .25f;
            const float slow = .82f + .18f * std::sin (twoPi * (float) (seed % 7 + 1) * time);
            audio->setSample (0, sample, value * slow);
            audio->setSample (1, sample, value * (.94f + .06f * std::sin (motion * .031f + 1.2f)));
        }
        replaceWithAudio ({ std::move (audio), 48000.0, "Generated Particle " + juce::String (seed + 1) });
    }

    void ParticleSamplerProcessor::applyFactoryPresetExtraState (const juce::String& extra)
    {
        // A program brings its own generated sound, unless the user has put
        // their own in: that stays, and only the settings change.
        if (extra.startsWith ("particle:") && ! hasOwnSource())
            installGeneratedSource (juce::jlimit (0, 31, extra.fromFirstOccurrenceOf (":", false, false).getIntValue()));
    }

    bool ParticleSamplerProcessor::hasOwnSource() const
    {
        if (getNumZones() <= 0)
            return false;
        const auto zone = getZone (0);
        return zone.sample != nullptr && ! zone.name.startsWith ("Generated Particle");
    }

    void ParticleSamplerProcessor::useBuiltInSource()
    {
        installGeneratedSource (juce::jlimit (0, 31, getCurrentProgram()));
    }

    void ParticleSamplerProcessor::prepareToPlay (double sampleRate, int maximumBlockSize)
    {
        runningSampleRate = juce::jmax (8000.0, sampleRate);
        requestedCapture.fetch_and (~std::uint64_t (1));
        readyCapture.store (0);
        recordedSamples.store (0);
        recordingBuffer.setSize (2, (int) std::ceil (runningSampleRate * 20.0), false, true, false);
        recordingBuffer.clear();
        captureCapacity.store (recordingBuffer.getNumSamples());
        appliedCapture.store (requestedCapture.load() >> 1);
        dcInput = dcOutput = {};
        displayKeyDown.fill (false);
        displayKeysHeld = 0;
        displayNewestNote = -1;
        displayLfoCycles[0] = displayLfoCycles[1] = displayTravel = 0.0;
        displayLevel = 0.0f;
        uiLevel.store (0.0f, std::memory_order_relaxed);
        uiKeysHeld.store (0, std::memory_order_relaxed);
        uiNewestNote.store (-1, std::memory_order_relaxed);
        SamplerProcessor::prepareToPlay (sampleRate, maximumBlockSize);
    }

    void ParticleSamplerProcessor::beginRecording()
    {
        readyCapture.store (0);
        requestedCapture.store ((++nextCapture << 1) | 1u);
    }

    bool ParticleSamplerProcessor::finishRecording()
    {
        const auto request = requestedCapture.fetch_and (~std::uint64_t (1));
        readyCapture.store (request >> 1);
        // A stopped host can finish immediately. An in-flight block is allowed
        // to finish its bounded write; the editor retries on its next timer tick.
        if (captureWriterActive.load()) return false;
        if ((request >> 1) != appliedCapture.load())
        { readyCapture.store (0); return false; }
        const int captured = juce::jlimit (0, recordingBuffer.getNumSamples(), recordedSamples.load());
        if (captured < 32) { readyCapture.store (0); return false; }
        auto audio = std::make_shared<juce::AudioBuffer<float>> (2, captured);
        for (int channel = 0; channel < 2; ++channel)
            audio->copyFrom (channel, 0, recordingBuffer, channel, 0, captured);
        const int fade = juce::jmin (captured / 2, (int) (runningSampleRate * .006));
        for (int channel = 0; channel < 2; ++channel)
        {
            audio->applyGainRamp (channel, 0, fade, 0.0f, 1.0f);
            audio->applyGainRamp (channel, captured - fade, fade, 1.0f, 0.0f);
        }
        replaceWithAudio ({ std::move (audio), runningSampleRate, "Captured Particle" });
        readyCapture.store (0);
        return true;
    }

    float ParticleSamplerProcessor::recordingProgress() const noexcept
    {
        const int capacity = captureCapacity.load();
        return capacity > 0 && (requestedCapture.load() >> 1) == appliedCapture.load()
            ? (float) recordedSamples.load() / (float) capacity : 0.0f;
    }

    void ParticleSamplerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        captureWriterActive.store (true);
        auto request = requestedCapture.load();
        if ((request & 1u) != 0)
        {
            const auto generation = request >> 1;
            if (generation != appliedCapture.load())
            {
                recordedSamples.store (0);
                appliedCapture.store (generation);
            }
            int position = recordedSamples.load();
            const int available = recordingBuffer.getNumSamples() - position;
            const int count = juce::jmin (available, buffer.getNumSamples());
            if (count > 0)
                for (int channel = 0; channel < 2; ++channel)
                    recordingBuffer.copyFrom (channel, position, buffer,
                        juce::jmin (channel, buffer.getNumChannels() - 1), 0, count);
            position += count;
            recordedSamples.store (position);
            if (position >= recordingBuffer.getNumSamples()
                && requestedCapture.compare_exchange_strong (request, request & ~std::uint64_t (1)))
            {
                readyCapture.store (generation);
            }
        }
        captureWriterActive.store (false);
        SamplerProcessor::processBlock (buffer, midi);
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto event = midi.begin();
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            {
                const int stateChannel = juce::jmin (channel, 1);
                while (event != midi.end() && (*event).samplePosition <= sample)
                {
                    if ((*event).getMessage().isAllSoundOff())
                        dcInput[(size_t) stateChannel] = dcOutput[(size_t) stateChannel] = 0.0f;
                    ++event;
                }
                const float input = buffer.getSample (channel, sample);
                float output = input - dcInput[(size_t) stateChannel]
                             + outputDcCoefficient() * dcOutput[(size_t) stateChannel];
                dcInput[(size_t) stateChannel] = input;
                dcOutput[(size_t) stateChannel] = output;
                if (! std::isfinite (output)) output = 0.0f;
                const float magnitude = std::abs (output);
                if (magnitude > .985f)
                    output = std::copysign (.985f + .015f
                        * (1.0f - std::exp (-(magnitude - .985f) * 5.0f)), output);
                buffer.setSample (channel, sample, output);
            }
        }
        publishDisplayState (buffer, midi);
    }

    // Display data only: nothing here touches the sound. No allocation, no
    // locks; relaxed atomics.
    void ParticleSamplerProcessor::publishDisplayState (const juce::AudioBuffer<float>& buffer,
                                                        const juce::MidiBuffer& midi) noexcept
    {
        const int numSamples = buffer.getNumSamples();
        const double rate = juce::jmax (8000.0, runningSampleRate);
        int newestFrom = 0;                       // where in this block the newest note began
        for (const auto meta : midi)
        {
            if (meta.numBytes > 3) continue;      // not a note or controller
            const auto message = meta.getMessage();
            if (message.isNoteOn())
            {
                const auto note = (size_t) juce::jlimit (0, 127, message.getNoteNumber());
                if (! displayKeyDown[note]) { displayKeyDown[note] = true; ++displayKeysHeld; }
                displayNewestNote = (int) note;
                displayLfoCycles[0] = displayLfoCycles[1] = displayTravel = 0.0;
                displayDirection = currentSettings.reverse ? -1.0 : 1.0;
                newestFrom = juce::jlimit (0, numSamples, meta.samplePosition);
                uiStartPosition.store (currentSettings.grainPosition01, std::memory_order_relaxed);
            }
            else if (message.isNoteOff())
            {
                const auto note = (size_t) juce::jlimit (0, 127, message.getNoteNumber());
                if (displayKeyDown[note]) { displayKeyDown[note] = false; --displayKeysHeld; }
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                displayKeyDown.fill (false);
                displayKeysHeld = 0;
            }
        }

        const double blockSeconds = (double) numSamples / rate;
        float peak = 0.0f;
        for (int channel = 0; channel < juce::jmin (2, buffer.getNumChannels()); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, numSamples));
        displayLevel = juce::jmax (peak, displayLevel * (float) std::exp (-blockSeconds / 0.25));
        if (displayLevel < 1.0e-6f) displayLevel = 0.0f;

        // The newest note's scan: its two LFOs run from zero when it starts,
        // and with Freeze off it moves through the sound at its own pitch.
        // Stops counting once everything has died away.
        if (displayNewestNote >= 0 && (displayKeysHeld > 0 || displayLevel > 1.0e-4f))
        {
            const double seconds = (double) (numSamples - newestFrom) / rate;
            displayLfoCycles[0] += (double) currentSettings.lfoRate * seconds;
            displayLfoCycles[1] += (double) currentSettings.lfo2Rate * seconds;
            const double semitones = (double) (displayNewestNote - currentSettings.rootNote)
                                   + (double) currentSettings.tuneSemitones
                                   + (double) currentSettings.fineCents / 100.0;
            displayTravel += displayDirection * std::pow (2.0, semitones / 12.0) * seconds;
        }

        uiLevel.store (displayLevel, std::memory_order_relaxed);
        uiKeysHeld.store (displayKeysHeld, std::memory_order_relaxed);
        uiNewestNote.store (displayNewestNote, std::memory_order_relaxed);
        uiLfo1Cycles.store ((float) displayLfoCycles[0], std::memory_order_relaxed);
        uiLfo2Cycles.store ((float) displayLfoCycles[1], std::memory_order_relaxed);
        uiTravelSeconds.store ((float) displayTravel, std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* ParticleSamplerProcessor::createEditor()
    {
        return new ParticleSamplerEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ParticleSamplerProcessor();
}
#endif
