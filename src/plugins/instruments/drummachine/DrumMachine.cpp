#include "DrumMachine.h"
#include "core/StarterContent.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // Default pad layout — notes/names overlap the host's drum-grid map so the
    // grid and this machine pair up out of the box. Hats share a choke group.
    struct PadDefault { int note; const char* name; int choke; };
    static const PadDefault kDefaults[kNumPads] = {
        { 36, "Kick",      0 }, { 38, "Snare",    0 }, { 37, "Rim",      0 }, { 39, "Clap",    0 },
        { 42, "ClosedHat", 1 }, { 46, "OpenHat",  1 }, { 44, "PedalHat", 1 }, { 54, "Tamb",    0 },
        { 45, "LowTom",    0 }, { 47, "MidTom",   0 }, { 48, "HiTom",    0 }, { 50, "HiTom2",  0 },
        { 49, "Crash",     0 }, { 51, "Ride",     0 }, { 55, "Splash",   0 }, { 53, "Bell",    0 },
    };

    APVTS::ParameterLayout DrumMachineProcessor::layout()
    {
        APVTS::ParameterLayout l;
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "level", 1 }, "Level",
                   juce::NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -4.4f));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "revdecay", 1 }, "Reverb Decay",
                   juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.55f));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "delaytime", 1 }, "Delay Time",
                   juce::NormalisableRange<float> (20.0f, 1000.0f, 1.0f, 0.4f), 280.0f));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "delayfeedback", 1 }, "Delay Feedback",
                   juce::NormalisableRange<float> (0.0f, 0.9f, 0.001f), 0.34f));
        return l;
    }

    DrumMachineProcessor::DrumMachineProcessor()
        : PluginBase ("Dish Soap DrumMachine", layout(), true, false, kNumPads)
    {
        formats.registerBasicFormats();
        levelParam = apvts.getRawParameterValue ("level");
        reverbDecayParam = apvts.getRawParameterValue ("revdecay");
        delayTimeParam = apvts.getRawParameterValue ("delaytime");
        delayFeedbackParam = apvts.getRawParameterValue ("delayfeedback");

        for (int i = 0; i < kNumPads; ++i)
        {
            pads[(size_t) i].note = kDefaults[i].note;
            pads[(size_t) i].name = kDefaults[i].name;
            pads[(size_t) i].chokeGroup = kDefaults[i].choke;
        }

        // These are sample-independent kit VOICINGS: they reshape whatever
        // samples are currently loaded. The extra-state payload deliberately
        // preserves those samples; future shipped factory kits can flip the
        // payload's replaceSamples flag and embed licensed audio in the same
        // schema without changing PluginBase again.
        const auto defaults = pads;
        auto addProgram = [this, &defaults] (juce::String name, float level,
                                             const std::function<void()>& configure)
        {
            pads = defaults;
            configure();
            FactoryPreset preset;
            preset.name = std::move (name);
            preset.values = { { "level", level } };
            preset.extraState = capturePadPresetState (false);
            factoryPresets.push_back (std::move (preset));
        };

        addProgram ("Init Kit", -4.4f, [] {});
        addProgram ("Tight & Punchy", -5.4f, [this]
        {
            pads[0].gainDb = 2.0f; pads[0].decay = 0.65f; pads[0].tune = -1.0f;
            pads[0].drive = 0.18f;
            pads[1].gainDb = 1.0f; pads[1].decay = 0.48f;
            pads[1].drive = 0.10f; pads[1].revSend = 0.08f;
            pads[3].decay = 0.35f;
            pads[4].gainDb = -2.0f; pads[4].decay = 0.10f;
            pads[5].gainDb = -2.0f; pads[5].decay = 0.42f;
            pads[6].gainDb = -3.0f; pads[6].decay = 0.16f;
        });
        addProgram ("Wide Electronic", -6.4f, [this]
        {
            for (int i = 0; i < kNumPads; ++i)
                pads[(size_t) i].pan = juce::jmap ((float) i, 0.0f,
                                                   (float) kNumPads - 1.0f, -0.65f, 0.65f);
            pads[0].pan = 0.0f; pads[1].pan = 0.0f; pads[3].pan = 0.0f;
            for (int i : { 4, 5, 6 })
            {
                pads[(size_t) i].filterType = 2;
                pads[(size_t) i].cutoff = 5200.0f;
                pads[(size_t) i].reso = 0.12f;
            }
            pads[8].tune = -2.0f; pads[10].tune = 2.0f; pads[11].tune = 4.0f;
            pads[1].revSend = 0.18f; pads[3].revSend = 0.22f;
            pads[4].delSend = 0.08f; pads[5].delSend = 0.14f;
        });
        addProgram ("Sixteen Outputs", -4.4f, [this]
        {
            for (int i = 0; i < kNumPads; ++i)
                pads[(size_t) i].outputBus = i;
        });
        pads = defaults;
        for (int i = 0; i < kNumPads; ++i)
        {
            auto sound = starter::drum (i);
            pads[(size_t) i].layers.push_back ({ sound.buffer, sound.sampleRate, sound.name, 1, 127 });
        }
    }

    juce::String DrumMachineProcessor::capturePadPresetState (bool includeSamples) const
    {
        juce::XmlElement root ("DrumMachineFactoryState");
        root.setAttribute ("version", 2);
        root.setAttribute ("replaceSamples", includeSamples);
        for (int i = 0; i < kNumPads; ++i)
        {
            const auto& p = pads[(size_t) i];
            auto* e = root.createNewChildElement ("Pad");
            e->setAttribute ("index", i); e->setAttribute ("note", p.note);
            e->setAttribute ("name", p.name); e->setAttribute ("gain", p.gainDb);
            e->setAttribute ("pan", p.pan); e->setAttribute ("tune", p.tune);
            e->setAttribute ("attack", p.attack); e->setAttribute ("decay", p.decay);
            e->setAttribute ("start", p.start01); e->setAttribute ("end", p.end01);
            e->setAttribute ("reverse", p.reverse); e->setAttribute ("choke", p.chokeGroup);
            e->setAttribute ("mute", p.muted); e->setAttribute ("solo", p.soloed);
            e->setAttribute ("velsens", p.velSens); e->setAttribute ("ftype", p.filterType);
            e->setAttribute ("cutoff", p.cutoff); e->setAttribute ("reso", p.reso);
            e->setAttribute ("layermode", p.layerMode);
            e->setAttribute ("drive", p.drive); e->setAttribute ("revsend", p.revSend);
            e->setAttribute ("delsend", p.delSend);
            e->setAttribute ("output", p.outputBus);
            // Hold belongs with the sample (a chopped slice plays to its end),
            // so sample-preserving voicings leave it alone.
            if (includeSamples)
            {
                e->setAttribute ("hold", p.hold);
                for (const auto& layer : p.layers)
                    if (layer.sample != nullptr)
                    {
                        auto* le = e->createNewChildElement ("Layer");
                        le->setAttribute ("name", layer.name);
                        le->setAttribute ("rate", layer.sampleRate);
                        le->setAttribute ("vellow", layer.velocityLow);
                        le->setAttribute ("velhigh", layer.velocityHigh);
                        le->addTextElement (encodeAudioBase64 (*layer.sample, layer.sampleRate));
                    }
            }
        }
        return root.toString (juce::XmlElement::TextFormat().singleLine());
    }

    void DrumMachineProcessor::applyFactoryPresetExtraState (const juce::String& payload)
    {
        auto xml = juce::XmlDocument::parse (payload);
        const int version = xml != nullptr ? xml->getIntAttribute ("version") : 0;
        if (xml == nullptr || ! xml->hasTagName ("DrumMachineFactoryState")
                           || version < 1 || version > 2)
            return;

        const bool replaceSamples = xml->getBoolAttribute ("replaceSamples", false);
        suspendProcessing (true);
        for (auto* e : xml->getChildWithTagNameIterator ("Pad"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (! juce::isPositiveAndBelow (i, kNumPads)) continue;
            auto& p = pads[(size_t) i];
            p.note = e->getIntAttribute ("note", p.note);
            p.gainDb = (float) e->getDoubleAttribute ("gain", p.gainDb);
            p.pan = (float) e->getDoubleAttribute ("pan", p.pan);
            p.tune = (float) e->getDoubleAttribute ("tune", p.tune);
            p.attack = (float) e->getDoubleAttribute ("attack", p.attack);
            p.decay = (float) e->getDoubleAttribute ("decay", p.decay);
            p.start01 = (float) e->getDoubleAttribute ("start", p.start01);
            p.end01 = (float) e->getDoubleAttribute ("end", p.end01);
            p.reverse = e->getBoolAttribute ("reverse", p.reverse);
            p.chokeGroup = e->getIntAttribute ("choke", p.chokeGroup);
            p.muted = e->getBoolAttribute ("mute", p.muted);
            p.soloed = e->getBoolAttribute ("solo", p.soloed);
            p.velSens = (float) e->getDoubleAttribute ("velsens", p.velSens);
            p.filterType = e->getIntAttribute ("ftype", p.filterType);
            p.cutoff = (float) e->getDoubleAttribute ("cutoff", p.cutoff);
            p.reso = (float) e->getDoubleAttribute ("reso", p.reso);
            p.drive = juce::jlimit (0.0f, 1.0f,
                                    (float) e->getDoubleAttribute ("drive", p.drive));
            p.revSend = juce::jlimit (0.0f, 1.0f,
                                      (float) e->getDoubleAttribute ("revsend", p.revSend));
            p.delSend = juce::jlimit (0.0f, 1.0f,
                                      (float) e->getDoubleAttribute ("delsend", p.delSend));
            p.outputBus = juce::jlimit (0, kNumPads - 1,
                                        e->getIntAttribute ("output", p.outputBus));

            if (replaceSamples)
            {
                p.name = e->getStringAttribute ("name", p.name);
                p.hold = e->getBoolAttribute ("hold", false);
                p.layerMode = juce::jlimit (0, 3, e->getIntAttribute ("layermode", 0));
                p.layers.clear();
                for (auto* le : e->getChildWithTagNameIterator ("Layer"))
                {
                    if ((int) p.layers.size() >= kMaxDrumPadLayers) break;
                    auto loaded = decodeAudioBase64 (formats, le->getAllSubText());
                    if (loaded.buffer != nullptr)
                        p.layers.push_back ({ loaded.buffer,
                            le->getDoubleAttribute ("rate", loaded.sampleRate),
                            le->getStringAttribute ("name", "-"),
                            juce::jlimit (1, 127, le->getIntAttribute ("vellow", 1)),
                            juce::jlimit (1, 127, le->getIntAttribute ("velhigh", 127)) });
                }

                // Version-one factory payloads embedded one sample as Pad text.
                if (p.layers.empty())
                {
                    auto loaded = decodeAudioBase64 (formats, e->getAllSubText());
                    if (loaded.buffer != nullptr)
                        p.layers.push_back ({ loaded.buffer,
                            e->getDoubleAttribute ("rate", loaded.sampleRate), p.name, 1, 127 });
                }
                p.rrIndex = 0;
            }
        }
        suspendProcessing (false);
        sendChangeMessage();
    }

    void DrumMachineProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        hostRate = sampleRate;
        for (auto& v : voices) { v.voice.setOutputRate (sampleRate); v.active = false; }

        const int blockSize = juce::jmax (16, maxBlock);
        preparedBlockSize = blockSize;
        uiTriggerRead.store (0, std::memory_order_relaxed);
        uiTriggerWrite.store (0, std::memory_order_relaxed);
        panicSamples.assign ((size_t) blockSize, 0);
        for (auto& padBuffer : padBuffers)
            padBuffer.setSize (2, blockSize);
        for (auto& padStages : padSaturation)
            for (auto& saturation : padStages)
                saturation.reset();
        reverbBus.setSize (2, blockSize);
        delayBus.setSize (2, blockSize);

        sendReverb.prepare (sampleRate);
        sendReverb.reset();
        const int maxDelay = (int) (1.1 * sampleRate) + 4;
        for (int channel = 0; channel < 2; ++channel)
        {
            sendDelay[(size_t) channel].prepare (maxDelay);
            sendDelay[(size_t) channel].reset();
            sendDelayTone[(size_t) channel].makeLowpass (sampleRate, 6000.0f, 0.707f);
            sendDelayTone[(size_t) channel].reset();
        }
    }

    void DrumMachineProcessor::startPad (int padIndex, float velocity, int sampleOffset)
    {
        auto& p = pads[(size_t) padIndex];
        const int layerIndex = p.pickLayer (velocity);
        if (! juce::isPositiveAndBelow (layerIndex, (int) p.layers.size()))
            return;
        const auto& layer = p.layers[(size_t) layerIndex];
        if (layer.sample == nullptr) return;

        // Choke: silence any voice in the same non-zero group.
        if (p.chokeGroup != 0)
            for (auto& v : voices)
                if (v.active && v.chokeGroup == p.chokeGroup)
                    v.active = false;

        // Pick a free slot, else steal the oldest.
        VoiceSlot* slot = nullptr;
        for (auto& v : voices) if (! v.active) { slot = &v; break; }
        if (slot == nullptr)
        {
            slot = &voices[0];
            for (auto& v : voices) if (v.age < slot->age) slot = &v;
        }

        dsp::SampleSettings s;
        s.rootNote      = p.note;            // play at original pitch + tune
        s.tuneSemitones = p.tune;
        s.gain          = juce::Decibels::decibelsToGain (p.gainDb);
        s.pan           = p.pan;
        s.velSens       = p.velSens;
        s.reverse       = p.reverse;
        s.loop          = false;
        s.playStart01   = p.start01;
        s.playEnd01     = p.end01;
        // One-shot: sustain 0, so the pad fades out over Decay. Hold keeps
        // full level until the sample (or its end marker) runs out instead.
        s.env           = { p.attack, p.decay, p.hold ? 1.0f : 0.0f, 0.01f };
        if (p.filterType > 0)                // per-pad tone shaping (static filter, no env)
        {
            s.filterOn     = true;
            s.filterType   = p.filterType - 1;   // 0 LP, 1 HP, 2 BP
            s.filterCutoff = p.cutoff;
            s.filterReso   = p.reso;
        }

        slot->held = layer.sample;
        slot->chokeGroup = p.chokeGroup;
        slot->padIndex = padIndex;
        slot->age = ++ageCounter;
        slot->active = true;
        slot->voice.start (slot->held.get(), layer.sampleRate, p.note, velocity, s);
        padFlash[(size_t) padIndex].store (1.0f, std::memory_order_relaxed);
        juce::ignoreUnused (sampleOffset);
    }

    void DrumMachineProcessor::renderVoices (juce::AudioBuffer<float>& buffer, int start, int num)
    {
        if (num <= 0) return;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            v.voice.renderAdd (padBuffers[(size_t) v.padIndex], start, num);
            if (! v.voice.isActive()) v.active = false;
        }
        juce::ignoreUnused (buffer);
    }

    void DrumMachineProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();
        const int totalSamples = buffer.getNumSamples();
        if (totalSamples <= 0 || preparedBlockSize <= 0) return;

        for (int start = 0; start < totalSamples; start += preparedBlockSize)
        {
            const int chunkSamples = juce::jmin (preparedBlockSize, totalSamples - start);
            juce::AudioBuffer<float> chunk (buffer.getArrayOfWritePointers(),
                                            buffer.getNumChannels(), start, chunkSamples);
            processChunk (chunk, midi, start, totalSamples);
        }
    }

    void DrumMachineProcessor::processChunk (juce::AudioBuffer<float>& buffer,
                                             const juce::MidiBuffer& midi,
                                             int chunkStart, int totalSamples)
    {
        const int numSamples = buffer.getNumSamples();
        const int chunkEnd = chunkStart + numSamples;
        const bool isLastChunk = chunkEnd >= totalSamples;
        std::fill_n (panicSamples.begin(), numSamples, (std::uint8_t) 0);
        for (auto& padBuffer : padBuffers) padBuffer.clear (0, numSamples);
        reverbBus.clear (0, numSamples);
        delayBus.clear (0, numSamples);

        // Drain editor audition triggers queued from the message thread.
        if (chunkStart == 0)
        {
            unsigned int read = uiTriggerRead.load (std::memory_order_relaxed);
            const unsigned int write = uiTriggerWrite.load (std::memory_order_acquire);
            while (read != write)
            {
                const auto trig = uiTriggerQueue[(size_t) read];
                startPad (trig.pad, trig.velocity, 0);
                read = (read + 1u) % (unsigned int) uiTriggerQueue.size();
            }
            uiTriggerRead.store (read, std::memory_order_release);
        }

        const bool solo = anySolo();

        // Render in segments between MIDI events so hits are sample-accurate.
        int pos = 0;
        for (const auto meta : midi)
        {
            if (chunkStart > 0 && meta.samplePosition < chunkStart) continue;
            if (! isLastChunk && meta.samplePosition >= chunkEnd) break;
            const int evPos = juce::jlimit (pos, numSamples - 1, meta.samplePosition - chunkStart);
            renderVoices (buffer, pos, evPos - pos);
            pos = evPos;

            const auto msg = meta.getMessage();
            if (msg.isAllSoundOff())
            {
                for (auto& voice : voices) voice.active = false;
                panicSamples[(size_t) evPos] = 1;
            }
            if (msg.isNoteOn())
                for (int i = 0; i < kNumPads; ++i)
                    if (pads[(size_t) i].note == msg.getNoteNumber())
                    {
                        if (pads[(size_t) i].muted || (solo && ! pads[(size_t) i].soloed)) break;
                        startPad (i, msg.getFloatVelocity(), evPos);
                        break;
                    }
        }
        renderVoices (buffer, pos, numSamples - pos);

        // Per-pad post-voice insert chain. The filtered/enveloped SampleVoice feeds
        // an antialiased drive stage, then the selected dry output and shared sends.
        auto main = getBusBuffer (buffer, false, 0);
        const int mainChannels = juce::jmin (2, main.getNumChannels());
        for (int padIndex = 0; padIndex < kNumPads; ++padIndex)
        {
            auto& padBuffer = padBuffers[(size_t) padIndex];
            const auto& p = pads[(size_t) padIndex];
            if (p.drive > 0.0001f)
            {
                const float driveGain = 1.0f + juce::jlimit (0.0f, 1.0f, p.drive) * 5.0f;
                const float driveNorm = 1.0f / std::tanh (driveGain);
                for (int channel = 0; channel < 2; ++channel)
                {
                    auto* samples = padBuffer.getWritePointer (channel);
                    auto& saturation = padSaturation[(size_t) padIndex][(size_t) channel];
                    for (int sample = 0; sample < numSamples; ++sample)
                    {
                        if (panicSamples[(size_t) sample]) saturation.reset();
                        samples[sample] = saturation.process (samples[sample], driveGain, driveNorm);
                    }
                }
            }
            else
                for (auto& saturation : padSaturation[(size_t) padIndex]) saturation.reset();

            // For the editor: this pad's level as it leaves the pad.
            {
                const float peak = padBuffer.getMagnitude (0, numSamples);
                auto& published = padPeak[(size_t) padIndex];
                if (peak > published.load (std::memory_order_relaxed))
                    published.store (peak, std::memory_order_relaxed);
            }

            const int busIndex = juce::jlimit (0, getBusCount (false) - 1, p.outputBus);
            auto* outputBus = getBus (false, busIndex);
            auto output = outputBus != nullptr && outputBus->isEnabled()
                            ? getBusBuffer (buffer, false, busIndex) : main;
            if (output.getNumChannels() == 1)
            {
                output.addFrom (0, 0, padBuffer, 0, 0, numSamples, 0.5f);
                output.addFrom (0, 0, padBuffer, 1, 0, numSamples, 0.5f);
            }
            else
                for (int channel = 0; channel < juce::jmin (2, output.getNumChannels()); ++channel)
                    output.addFrom (channel, 0, padBuffer, channel, 0, numSamples);

            for (int channel = 0; channel < mainChannels; ++channel)
            {
                if (p.revSend > 0.0001f)
                    reverbBus.addFrom (channel, 0, padBuffer, channel, 0, numSamples,
                                       juce::jlimit (0.0f, 1.0f, p.revSend));
                if (p.delSend > 0.0001f)
                    delayBus.addFrom (channel, 0, padBuffer, channel, 0, numSamples,
                                      juce::jlimit (0.0f, 1.0f, p.delSend));
            }
        }

        sendReverb.setParams (reverbDecayParam->load(), 0.3f, 1.0f, 1.0f);
        sendReverb.setRoomSize (0.7f);
        sendReverb.setModulation (4.0f);
        if (mainChannels > 0)
        {
            auto* reverbLeft = reverbBus.getWritePointer (0);
            auto* reverbRight = reverbBus.getWritePointer (mainChannels > 1 ? 1 : 0);
            auto* outputLeft = main.getWritePointer (0);
            auto* outputRight = main.getWritePointer (mainChannels > 1 ? 1 : 0);
            for (int sample = 0; sample < numSamples; ++sample)
            {
                float left = reverbLeft[sample], right = reverbRight[sample];
                if (panicSamples[(size_t) sample]) sendReverb.reset();
                sendReverb.process (left, right);
                outputLeft[sample] += left;
                if (mainChannels > 1) outputRight[sample] += right;
            }

            const float delaySamples = juce::jlimit (1.0f, (float) (hostRate * 1.05),
                delayTimeParam->load() * 0.001f * (float) hostRate);
            const float feedback = delayFeedbackParam->load();
            for (int channel = 0; channel < mainChannels; ++channel)
            {
                auto* input = delayBus.getWritePointer (channel);
                auto* outputSamples = main.getWritePointer (channel);
                for (int sample = 0; sample < numSamples; ++sample)
                {
                    if (panicSamples[(size_t) sample])
                    { sendDelay[(size_t) channel].reset(); sendDelayTone[(size_t) channel].reset(); }
                    const float wet = sendDelay[(size_t) channel].read (delaySamples);
                    sendDelay[(size_t) channel].write (
                        input[sample] + sendDelayTone[(size_t) channel].process (wet) * feedback);
                    outputSamples[sample] += wet;
                }
            }
        }

        buffer.applyGain (juce::Decibels::decibelsToGain (levelParam->load()));
    }

    // ── Sample loading / audition ────────────────────────────────────────────────
    void DrumMachineProcessor::loadPadSample (int padIndex, const juce::File& file)
    {
        auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr)
            return;

        suspendProcessing (true);
        auto& p = pads[(size_t) padIndex];
        p.layers.clear();
        p.layers.push_back ({ loaded.buffer, loaded.sampleRate, loaded.name, 1, 127 });
        p.layerMode = 0;
        p.rrIndex = 0;
        p.name = loaded.name;
        suspendProcessing (false);
        updateHostDisplay();
        sendChangeMessage();
    }

    void DrumMachineProcessor::addPadLayer (int padIndex, const juce::File& file)
    {
        auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr) return;
        auto& p = pads[(size_t) juce::jlimit (0, kNumPads - 1, padIndex)];
        if ((int) p.layers.size() >= kMaxDrumPadLayers) return;
        suspendProcessing (true);
        if (p.layers.empty()) p.name = loaded.name;
        p.layers.push_back ({ loaded.buffer, loaded.sampleRate, loaded.name, 1, 127 });
        if (p.layers.size() > 1 && p.layerMode == 0) p.layerMode = 1;
        p.rrIndex = 0;
        suspendProcessing (false);
        rebalancePadVelocityLayers (padIndex);
        updateHostDisplay();
        sendChangeMessage();
    }

    void DrumMachineProcessor::removePadLayer (int padIndex, int layerIndex)
    {
        auto& p = pads[(size_t) juce::jlimit (0, kNumPads - 1, padIndex)];
        if (! juce::isPositiveAndBelow (layerIndex, (int) p.layers.size())) return;
        suspendProcessing (true);
        p.layers.erase (p.layers.begin() + layerIndex);
        p.rrIndex = 0;
        if (p.layers.size() <= 1) p.layerMode = 0;
        suspendProcessing (false);
        updateHostDisplay();
        sendChangeMessage();
    }

    void DrumMachineProcessor::rebalancePadVelocityLayers (int padIndex)
    {
        auto& p = pads[(size_t) juce::jlimit (0, kNumPads - 1, padIndex)];
        const int count = (int) p.layers.size();
        if (count <= 0) return;
        suspendProcessing (true);
        for (int layer = 0; layer < count; ++layer)
        {
            p.layers[(size_t) layer].velocityLow = 1 + (layer * 127) / count;
            p.layers[(size_t) layer].velocityHigh = ((layer + 1) * 127) / count;
        }
        p.rrIndex = 0;
        suspendProcessing (false);
    }

    void DrumMachineProcessor::triggerPad (int padIndex, float velocity)
    {
        if (! juce::isPositiveAndBelow (padIndex, kNumPads))
            return;
        const unsigned int write = uiTriggerWrite.load (std::memory_order_relaxed);
        const unsigned int next = (write + 1u) % (unsigned int) uiTriggerQueue.size();
        if (next == uiTriggerRead.load (std::memory_order_acquire))
            return;
        uiTriggerQueue[(size_t) write] = { padIndex, juce::jlimit (0.0f, 1.0f, velocity) };
        uiTriggerWrite.store (next, std::memory_order_release);
    }

    // ── State (pads + samples embedded) ──────────────────────────────────────────
    void DrumMachineProcessor::getStateInformation (juce::MemoryBlock& dest)
    {
        juce::XmlElement root ("DishSoapDrumMachine");
        root.setAttribute ("version", 2);
        if (auto params = createParameterStateXml())
            root.addChildElement (new juce::XmlElement (*params));

        for (int i = 0; i < kNumPads; ++i)
        {
            auto& p = pads[(size_t) i];
            auto* e = root.createNewChildElement ("Pad");
            e->setAttribute ("note", p.note);
            e->setAttribute ("name", p.name);
            e->setAttribute ("gain", p.gainDb);
            e->setAttribute ("pan", p.pan);
            e->setAttribute ("tune", p.tune);
            e->setAttribute ("attack", p.attack);
            e->setAttribute ("decay", p.decay);
            e->setAttribute ("hold", p.hold);
            e->setAttribute ("start", p.start01);
            e->setAttribute ("end", p.end01);
            e->setAttribute ("reverse", p.reverse);
            e->setAttribute ("choke", p.chokeGroup);
            e->setAttribute ("mute", p.muted);
            e->setAttribute ("solo", p.soloed);
            e->setAttribute ("velsens", p.velSens);
            e->setAttribute ("ftype", p.filterType);
            e->setAttribute ("cutoff", p.cutoff);
            e->setAttribute ("reso", p.reso);
            e->setAttribute ("layermode", p.layerMode);
            e->setAttribute ("drive", p.drive);
            e->setAttribute ("revsend", p.revSend);
            e->setAttribute ("delsend", p.delSend);
            e->setAttribute ("output", p.outputBus);
            for (const auto& layer : p.layers)
                if (layer.sample != nullptr)
                {
                    auto* le = e->createNewChildElement ("Layer");
                    le->setAttribute ("name", layer.name);
                    le->setAttribute ("rate", layer.sampleRate);
                    le->setAttribute ("vellow", layer.velocityLow);
                    le->setAttribute ("velhigh", layer.velocityHigh);
                    le->addTextElement (encodeAudioBase64 (*layer.sample, layer.sampleRate));
                }
        }
        copyXmlToBinary (root, dest);
    }

    void DrumMachineProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr)
            return;

        if (auto* params = xml->getChildByName ("PARAMS"))
            if (! restoreParameterStateXml (*params)) return;

        int i = 0;
        for (auto* e : xml->getChildWithTagNameIterator ("Pad"))
        {
            if (i >= kNumPads) break;
            auto& p = pads[(size_t) i];
            p.note   = e->getIntAttribute ("note", p.note);
            p.name   = e->getStringAttribute ("name", p.name);
            p.gainDb = (float) e->getDoubleAttribute ("gain", 0.0);
            p.pan    = (float) e->getDoubleAttribute ("pan", 0.0);
            p.tune   = (float) e->getDoubleAttribute ("tune", 0.0);
            p.attack = (float) e->getDoubleAttribute ("attack", 0.001);
            p.decay  = (float) e->getDoubleAttribute ("decay", 4.0);
            p.hold   = e->getBoolAttribute ("hold", false);
            p.start01 = (float) e->getDoubleAttribute ("start", 0.0);
            p.end01   = (float) e->getDoubleAttribute ("end", 1.0);
            p.reverse = e->getBoolAttribute ("reverse", false);
            p.chokeGroup = e->getIntAttribute ("choke", 0);
            p.muted  = e->getBoolAttribute ("mute", false);
            p.soloed = e->getBoolAttribute ("solo", false);
            p.velSens = (float) e->getDoubleAttribute ("velsens", 1.0);
            p.filterType = e->getIntAttribute ("ftype", 0);
            p.cutoff = (float) e->getDoubleAttribute ("cutoff", 20000.0);
            p.reso   = (float) e->getDoubleAttribute ("reso", 0.0);
            p.layerMode = juce::jlimit (0, 3, e->getIntAttribute ("layermode", 0));
            p.drive = juce::jlimit (0.0f, 1.0f,
                                    (float) e->getDoubleAttribute ("drive", 0.0));
            p.revSend = juce::jlimit (0.0f, 1.0f,
                                      (float) e->getDoubleAttribute ("revsend", 0.0));
            p.delSend = juce::jlimit (0.0f, 1.0f,
                                      (float) e->getDoubleAttribute ("delsend", 0.0));
            p.outputBus = juce::jlimit (0, kNumPads - 1,
                                        e->getIntAttribute ("output", 0));

            suspendProcessing (true);
            p.layers.clear();
            for (auto* layerElement : e->getChildWithTagNameIterator ("Layer"))
            {
                if ((int) p.layers.size() >= kMaxDrumPadLayers) break;
                auto loaded = decodeAudioBase64 (formats, layerElement->getAllSubText());
                if (loaded.buffer != nullptr)
                    p.layers.push_back ({ loaded.buffer,
                        layerElement->getDoubleAttribute ("rate", loaded.sampleRate),
                        layerElement->getStringAttribute ("name", "-"),
                        juce::jlimit (1, 127, layerElement->getIntAttribute ("vellow", 1)),
                        juce::jlimit (1, 127, layerElement->getIntAttribute ("velhigh", 127)) });
            }

            // Migration from the original one-sample Pad-text schema.
            if (p.layers.empty())
            {
                const auto b64 = e->getAllSubText();
                if (b64.isNotEmpty())
                {
                    auto loaded = decodeAudioBase64 (formats, b64);
                    if (loaded.buffer != nullptr)
                        p.layers.push_back ({ loaded.buffer,
                            e->getDoubleAttribute ("rate", loaded.sampleRate), p.name, 1, 127 });
                }
            }
            p.rrIndex = 0;
            suspendProcessing (false);
            ++i;
        }
        sendChangeMessage();
    }
}

#include "DrumMachineEditor.h"

namespace dishsoap
{
    juce::AudioProcessorEditor* DrumMachineProcessor::createEditor()
    {
        return new DrumMachineEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DrumMachineProcessor();
}
#endif
