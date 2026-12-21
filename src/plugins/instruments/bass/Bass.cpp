#include "Bass.h"
#include "BassEditor.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout BassProcessor::layout()
    {
        using namespace juce; APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "wave", 1 }, "Main Wave",
            StringArray { "Sine", "Triangle", "Saw", "Pulse" }, 2));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "subOctave", 1 }, "Sub Register",
            StringArray { "Fundamental", "One Octave Down" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sub", 1 }, "Sub Level",
            NormalisableRange<float> (0, 1, .001f), .55f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "detune", 1 }, "Oscillator Detune",
            NormalisableRange<float> (0, 30, .1f), 4));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "phaseLock", 1 }, "Phase Stable", true));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "legato", 1 }, "Legato", true));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "priority", 1 }, "Note Priority",
            StringArray { "Last", "Low", "High" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "glide", 1 }, "Glide",
            NormalisableRange<float> (0, 800, 1, .4f), 65));
        auto env = [&result] (const char* id, const char* name, float max, float value)
        { result.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
            NormalisableRange<float> (0, max, .001f, .4f), value)); };
        env ("attack", "Attack", 2, .002f); env ("decay", "Decay", 3, .18f);
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sustain", 1 }, "Sustain",
            NormalisableRange<float> (0, 1, .001f), .82f));
        env ("release", "Release", 4, .16f);
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cutoff", 1 }, "Filter Cutoff",
            NormalisableRange<float> (40, 8000, 1, .32f), 1150));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Filter Resonance",
            NormalisableRange<float> (0, .92f, .001f), .2f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "filterAmount", 1 }, "Filter Envelope",
            NormalisableRange<float> (-1, 1, .001f), .55f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "filterDecay", 1 }, "Filter Decay",
            NormalisableRange<float> (.01f, 3, .001f, .38f), .24f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Filter Drive",
            NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "growl", 1 }, "Growl",
            NormalisableRange<float> (0, 1, .001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "growlTone", 1 }, "Growl Focus",
            NormalisableRange<float> (80, 3200, 1, .4f), 620));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "pluck", 1 }, "Pluck",
            NormalisableRange<float> (0, 1, .001f), .1f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "pickTone", 1 }, "Pick Tone",
            NormalisableRange<float> (400, 10000, 1, .4f), 3200));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "punch", 1 }, "Low Punch",
            NormalisableRange<float> (0, 1, .001f), .28f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "body", 1 }, "Body",
            NormalisableRange<float> (0, 1, .001f), .22f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "velocity", 1 }, "Velocity Response",
            NormalisableRange<float> (0, 1, .001f), .72f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Harmonic Width",
            NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "chorus", 1 }, "Harmonic Chorus",
            NormalisableRange<float> (0, 1, .001f), .05f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24, 6, .1f), -9));
        return result;
    }

    BassProcessor::BassProcessor() : PluginBase ("Dish Soap Bass", layout(), Kind::synth)
    {
        tailSeconds = 4;
        auto preset = [] (const char* name, float pWave, float pSubOct, float pSub, float pDetune,
                          float pLegato, float pGlide, float pCutoff, float pResonance, float pFilterAmount,
                          float pFilterDecay, float pDrive, float pGrowl, float pGrowlTone, float pPluck,
                          float pPickTone, float pPunch, float pBody, float pAttack, float pDecay,
                          float pSustain, float pRelease, float pWidth, float pChorus, float pOutput)
        {
            return FactoryPreset { name, {
                { "wave", pWave }, { "subOctave", pSubOct }, { "sub", pSub }, { "detune", pDetune },
                { "phaseLock", 1 }, { "legato", pLegato }, { "priority", 0 }, { "glide", pGlide },
                { "attack", pAttack }, { "decay", pDecay }, { "sustain", pSustain }, { "release", pRelease },
                { "cutoff", pCutoff }, { "resonance", pResonance }, { "filterAmount", pFilterAmount },
                { "filterDecay", pFilterDecay }, { "drive", pDrive }, { "growl", pGrowl },
                { "growlTone", pGrowlTone }, { "pluck", pPluck }, { "pickTone", pPickTone },
                { "punch", pPunch }, { "body", pBody }, { "velocity", .76f }, { "width", pWidth },
                { "chorus", pChorus }, { "output", pOutput } } };
        };
        factoryPresets = {
            preset("Init",2,0,.55f,4,1,65,1150,.2f,.55f,.24f,.18f,.18f,620,.1f,3200,.28f,.22f,.002f,.18f,.82f,.16f,.12f,.05f,-8.9f),
            preset("Pure Foundation",0,0,.72f,0,1,45,520,.05f,.12f,.3f,0,0,400,0,1800,.12f,.35f,.004f,.22f,.94f,.2f,0,0,-14.8f),
            preset("Deep Sine",0,1,.82f,0,1,90,360,.08f,.18f,.38f,.05f,.02f,300,0,1400,.22f,.42f,.008f,.28f,.9f,.28f,0,0,-13.3f),
            preset("Studio Triangle",1,0,.48f,2,1,38,980,.12f,.34f,.2f,.12f,.08f,520,.04f,2400,.2f,.34f,.003f,.16f,.86f,.14f,.06f,.03f,-13.1f),
            preset("Round Finger",1,0,.62f,1,1,55,740,.16f,.42f,.28f,.2f,.16f,480,.1f,1800,.24f,.52f,.004f,.22f,.78f,.2f,.05f,.02f,-14.3f),
            preset("Picked DI",1,0,.35f,1,0,0,1850,.08f,.72f,.12f,.14f,.18f,1100,.74f,7200,.32f,.2f,.001f,.12f,.58f,.11f,.14f,.05f,-12.7f),
            preset("Hard Pick",2,0,.26f,3,0,0,2600,.12f,.82f,.09f,.28f,.24f,1500,.92f,9400,.38f,.12f,.001f,.09f,.45f,.08f,.18f,.08f,-8.6f),
            preset("Muted Pick",1,0,.44f,0,0,0,920,.1f,.52f,.08f,.18f,.1f,700,.56f,3200,.22f,.3f,.001f,.08f,.28f,.07f,.04f,.01f,-8.8f),
            preset("Palmed Wire",3,0,.32f,1,0,0,760,.08f,.48f,.07f,.22f,.16f,640,.48f,2700,.36f,.48f,.001f,.07f,.2f,.06f,.03f,0,-9.7f),
            preset("Classic Saw",2,0,.5f,5,1,60,1180,.24f,.62f,.21f,.32f,.18f,720,.04f,3600,.28f,.22f,.002f,.18f,.82f,.15f,.1f,.04f,-8.3f),
            preset("Moody Mono",2,1,.58f,7,1,135,820,.32f,.68f,.32f,.38f,.28f,540,.02f,2200,.3f,.34f,.006f,.28f,.76f,.3f,.2f,.12f,-12.5f),
            preset("Acid Pressure",2,0,.28f,2,1,82,420,.78f,.96f,.11f,.44f,.22f,980,.03f,5200,.18f,.12f,.001f,.12f,.7f,.09f,.08f,.03f,-8.8f),
            preset("Rubber Pulse",3,0,.48f,4,1,95,680,.42f,.74f,.19f,.48f,.36f,620,.03f,2800,.26f,.28f,.002f,.2f,.78f,.18f,.12f,.05f,-13.2f),
            preset("Electro Bounce",3,1,.56f,6,1,110,940,.34f,.76f,.16f,.52f,.24f,820,.08f,4800,.42f,.26f,.001f,.16f,.72f,.13f,.18f,.09f,-11.7f),
            preset("808 Clean",0,1,1,0,1,170,280,.04f,.08f,.5f,.04f,0,280,0,900,.72f,.4f,.001f,.42f,.96f,.45f,0,0,-12.2f),
            preset("808 Knock",0,1,.92f,0,1,145,340,.06f,.18f,.34f,.08f,.06f,360,.03f,1600,1,.38f,.001f,.34f,.92f,.32f,0,0,-13.8f),
            preset("808 Burn",1,1,.84f,2,1,125,460,.1f,.28f,.3f,.34f,.48f,420,.02f,1800,.86f,.36f,.001f,.3f,.9f,.28f,.04f,.02f,-13.5f),
            preset("Sub Drop",0,1,1,0,1,420,240,.02f,-.1f,.7f,.02f,0,220,0,700,1,.44f,.001f,.5f,.94f,.55f,0,0,-11.9f),
            preset("Modern Growl",2,0,.38f,8,1,70,1320,.32f,.46f,.24f,.46f,.78f,760,.05f,5200,.26f,.16f,.002f,.2f,.8f,.16f,.38f,.16f,-11.1f),
            preset("Neon Growl",3,0,.3f,11,1,88,1680,.4f,.54f,.18f,.58f,.9f,1180,.08f,7400,.3f,.12f,.001f,.18f,.76f,.14f,.52f,.28f,-12.7f),
            preset("Reese Anchor",2,1,.5f,19,1,120,920,.28f,.38f,.4f,.48f,.62f,520,.02f,3200,.2f,.3f,.008f,.34f,.82f,.32f,.64f,.44f,-13),
            preset("Dark Neuro",3,1,.44f,15,1,75,620,.5f,.62f,.24f,.62f,.82f,440,.04f,2600,.24f,.26f,.003f,.2f,.76f,.18f,.48f,.3f,-12.9f),
            preset("Talking Low",2,0,.32f,6,1,105,1100,.46f,.7f,.2f,.44f,1,1480,.06f,6200,.24f,.12f,.002f,.18f,.74f,.16f,.32f,.2f,-11.3f),
            preset("Industrial Sub",3,1,.72f,9,0,0,720,.24f,.32f,.16f,.72f,.58f,360,.16f,8400,.48f,.36f,.001f,.14f,.58f,.12f,.24f,.1f,-13.2f),
            preset("Dub Weight",1,1,.82f,3,1,160,480,.38f,.44f,.58f,.38f,.18f,320,.02f,1400,.34f,.7f,.012f,.44f,.9f,.7f,.22f,.14f,-13.9f),
            preset("Reggae Round",1,0,.68f,1,1,85,620,.18f,.26f,.36f,.2f,.08f,380,.04f,1600,.18f,.64f,.006f,.3f,.86f,.42f,.08f,.04f,-16.1f),
            preset("Funk Snap",3,0,.34f,2,0,0,1420,.2f,.8f,.11f,.32f,.28f,920,.46f,6800,.3f,.26f,.001f,.1f,.54f,.09f,.2f,.08f,-14.1f),
            preset("Disco Octave",2,1,.7f,5,1,58,1160,.22f,.58f,.17f,.34f,.22f,720,.1f,4800,.32f,.38f,.002f,.16f,.78f,.15f,.28f,.18f,-12.3f),
            preset("Cinematic Floor",0,1,1,0,1,260,310,.28f,.18f,.9f,.2f,.16f,260,0,900,.42f,.88f,.18f,.8f,.82f,1.4f,.48f,.32f,-15),
            preset("Slow Pressure",1,1,.76f,4,1,340,560,.44f,.46f,.72f,.3f,.42f,420,.02f,1800,.36f,.74f,.12f,.62f,.8f,1.1f,.56f,.42f,-13.4f),
            preset("Bass Choir",1,0,.4f,13,1,180,1480,.3f,.22f,.8f,.36f,.54f,880,.01f,2600,.16f,.46f,.22f,.7f,.84f,1.5f,.82f,.72f,-14.8f),
            preset("Abyss Alarm",3,1,.84f,22,1,480,880,.74f,.86f,.18f,.82f,1,560,.22f,9800,.8f,.7f,.01f,.18f,.62f,.2f,1,.8f,-13.9f)
        };
        jassert (factoryPresets.size() == 32); jassert (validateFactoryPrograms().wasOk());
    }

    float BassProcessor::protect (float value) noexcept
    {
        if (! std::isfinite (value)) return 0;
        const float magnitude = std::abs (value);
        if (magnitude <= .98f) return value;
        return std::copysign (.98f + .02f * (1 - std::exp (-(magnitude - .98f) * 4)), value);
    }

    void BassProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = juce::jmax (8000.0, sampleRate);
        oscillator1.setSampleRate (sr); oscillator2.setSampleRate (sr); subOscillator.setSampleRate (sr);
        filter.setSampleRate (sr); filter.reset();
        ampEnvelope.setSampleRate (sr); filterEnvelope.setSampleRate (sr); pluckEnvelope.setSampleRate (sr);
        stereoDelay.assign (static_cast<size_t> (std::ceil (sr * .03)), 0);
        held.fill (false); sustained.fill (false); noteOrder.fill (0); noteVelocity.fill (0);
        activeNote = -1; gateOpen = sustainDown = false; stereoWrite = scopeDivider = 0;
        punchAge = 1; chorusPhase = 0.0; pickState = bodyState = growlState = stereoState = dcInput = dcOutput = lastEnergy = 0;
        smoothersReady = false; pullParameters();
        const std::array<std::pair<juce::SmoothedValue<float>*, float>, 11> smoothers {{
            { &subSmooth, sub }, { &detuneSmooth, detune }, { &cutoffSmooth, cutoff },
            { &resonanceSmooth, resonance }, { &filterAmountSmooth, filterAmount },
            { &driveSmooth, drive }, { &growlSmooth, growl }, { &growlToneSmooth, growlTone },
            { &widthSmooth, width }, { &chorusSmooth, chorus }, { &outputDbSmooth, outputDb } }};
        for (const auto& smoother : smoothers)
        {
            smoother.first->reset (sr, .025); smoother.first->setCurrentAndTargetValue (smoother.second);
        }
        smoothersReady = true;
    }

    void BassProcessor::pullParameters()
    {
        auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
        wave = static_cast<int> (get ("wave")); subOctave = static_cast<int> (get ("subOctave"));
        sub = get ("sub"); detune = get ("detune"); phaseLock = get ("phaseLock") > .5f;
        legato = get ("legato") > .5f; priority = static_cast<int> (get ("priority")); glide = get ("glide");
        attack = get ("attack"); decay = get ("decay"); sustain = get ("sustain"); release = get ("release");
        cutoff = get ("cutoff"); resonance = get ("resonance"); filterAmount = get ("filterAmount");
        filterDecay = get ("filterDecay"); drive = get ("drive"); growl = get ("growl");
        growlTone = get ("growlTone"); pluck = get ("pluck"); pickTone = get ("pickTone");
        punch = get ("punch"); body = get ("body"); velocityAmount = get ("velocity");
        width = get ("width"); chorus = get ("chorus"); outputDb = get ("output");
        ampEnvelope.setParameters ({ attack, decay, sustain, release });
        filterEnvelope.setParameters ({ 0.001f, filterDecay, 0, juce::jmin (filterDecay, .3f) });
        pluckEnvelope.setParameters ({ 0.0005f, .035f, 0, .03f });
        if (smoothersReady)
        {
            subSmooth.setTargetValue (sub); detuneSmooth.setTargetValue (detune);
            cutoffSmooth.setTargetValue (cutoff); resonanceSmooth.setTargetValue (resonance);
            filterAmountSmooth.setTargetValue (filterAmount); driveSmooth.setTargetValue (drive);
            growlSmooth.setTargetValue (growl); growlToneSmooth.setTargetValue (growlTone);
            widthSmooth.setTargetValue (width); chorusSmooth.setTargetValue (chorus);
            outputDbSmooth.setTargetValue (outputDb);
        }
    }

    int BassProcessor::selectNote() const noexcept
    {
        int chosen = -1;
        if (priority == 1)
        {
            for (int note = 0; note < 128; ++note) if (held[(size_t) note] || sustained[(size_t) note]) return note;
        }
        else if (priority == 2)
        {
            for (int note = 127; note >= 0; --note) if (held[(size_t) note] || sustained[(size_t) note]) return note;
        }
        else
        {
            std::uint32_t newest = 0;
            for (int note = 0; note < 128; ++note)
                if ((held[(size_t) note] || sustained[(size_t) note]) && noteOrder[(size_t) note] >= newest)
                { newest = noteOrder[(size_t) note]; chosen = note; }
        }
        return chosen;
    }

    void BassProcessor::beginNote (int note, float velocity, bool wasPlaying)
    {
        const bool retrigger = ! wasPlaying || ! legato;
        activeNote = note; targetHz = static_cast<float> (juce::MidiMessage::getMidiNoteInHertz (note));
        if (! wasPlaying || glide <= 0) currentHz = targetHz;
        if (retrigger)
        {
            ampEnvelope.noteOn(); filterEnvelope.noteOn(); pluckEnvelope.noteOn();
            punchAge = 0; punchPhase = 0;
            if (phaseLock) { oscillator1.reset(); oscillator2.reset(); subOscillator.reset(); }
        }
        gateOpen = true; noteVelocity[(size_t) note] = velocity;
    }

    void BassProcessor::releaseNote()
    {
        gateOpen = false; ampEnvelope.noteOff(); filterEnvelope.noteOff(); pluckEnvelope.noteOff();
    }

    void BassProcessor::handleMidi (const juce::MidiMessage& message)
    {
        if (message.isNoteOn())
        {
            const int note = message.getNoteNumber(); held[(size_t) note] = true; sustained[(size_t) note] = false;
            noteOrder[(size_t) note] = ++orderCounter; currentChannel = message.getChannel();
            noteVelocity[(size_t) note] = message.getFloatVelocity();
            // Legato joins notes that overlap: only while a note is still held
            // (the gate is open). A note after a gap, even one landing in the
            // previous note's release, starts fresh; treating the release as
            // "playing" skipped its attack and let it fade out with the old note.
            const int selected = selectNote();
            if (! gateOpen || selected != activeNote || selected == note)
                beginNote (selected, noteVelocity[(size_t) selected], gateOpen);
        }
        else if (message.isNoteOff())
        {
            const int note = message.getNoteNumber(); held[(size_t) note] = false;
            sustained[(size_t) note] = sustainDown;
            const int selected = selectNote();
            if (selected >= 0 && selected != activeNote) beginNote (selected, noteVelocity[(size_t) selected], true);
            else if (selected < 0) releaseNote();
        }
        else if (message.isSustainPedalOn()) sustainDown = true;
        else if (message.isSustainPedalOff())
        {
            sustainDown = false;
            for (int note = 0; note < 128; ++note) if (! held[(size_t) note]) sustained[(size_t) note] = false;
            const int selected = selectNote();
            if (selected >= 0 && selected != activeNote) beginNote (selected, noteVelocity[(size_t) selected], true);
            else if (selected < 0) releaseNote();
        }
        else if (message.isPitchWheel() && message.getChannel() == currentChannel)
            pitchBend = juce::jlimit (-1.0f, 1.0f,
                static_cast<float> (message.getPitchWheelValue() - 8192) / 8192.0f);
        else if (message.isController() && message.getControllerNumber() == 1)
            modWheel = static_cast<float> (message.getControllerValue()) / 127.0f;
        else if (message.isChannelPressure())
            pressure = static_cast<float> (message.getChannelPressureValue()) / 127.0f;
        else if (message.isAllSoundOff() && message.getChannel() == currentChannel)
        {
            held.fill (false); sustained.fill (false); gateOpen = false; activeNote = -1;
            ampEnvelope.reset(); filterEnvelope.reset(); pluckEnvelope.reset();
            filter.reset();
            pickState = bodyState = growlState = stereoState = dcInput = dcOutput = lastEnergy = 0;
            punchAge = 1;
            std::fill (stereoDelay.begin(), stereoDelay.end(), 0.0f);
        }
        else if (message.isAllNotesOff() && message.getChannel() == currentChannel)
        {
            for (size_t note = 0; note < held.size(); ++note)
            { sustained[note] = sustainDown && (held[note] || sustained[note]); held[note] = false; }
            if (! sustainDown) releaseNote();
        }
    }

    void BassProcessor::processRange (juce::AudioBuffer<float>& buffer, int start, int count)
    {
        const auto mainWave = static_cast<dsp::Oscillator::Wave> (wave == 0 ? 3 : wave == 1 ? 2 : wave == 2 ? 0 : 1);
        const float glideCoefficient = glide > 0 ? 1 - std::exp (-1 / (glide * .001f * static_cast<float> (sr))) : 1;
        const float velocity = activeNote >= 0 ? noteVelocity[(size_t) activeNote] : 0;
        const float velocityGain = 1 - velocityAmount + velocityAmount * (.2f + .8f * velocity);
        float peak = 0, harmonicEnergy = 0, cutoffNow = uiCutoff.load (std::memory_order_relaxed);
        for (int sample = start; sample < start + count; ++sample)
        {
            const float smoothedSub = subSmooth.getNextValue();
            const float smoothedDetune = detuneSmooth.getNextValue();
            const float smoothedCutoff = cutoffSmooth.getNextValue();
            const float smoothedResonance = resonanceSmooth.getNextValue();
            const float smoothedFilterAmount = filterAmountSmooth.getNextValue();
            const float smoothedDrive = driveSmooth.getNextValue();
            const float smoothedGrowl = growlSmooth.getNextValue();
            const float smoothedGrowlTone = growlToneSmooth.getNextValue();
            const float smoothedWidth = widthSmooth.getNextValue();
            const float smoothedChorus = chorusSmooth.getNextValue();
            const float outputGain = juce::Decibels::decibelsToGain (outputDbSmooth.getNextValue());
            currentHz += (targetHz - currentHz) * glideCoefficient;
            const float bend = std::pow (2.0f, pitchBend * 2.0f / 12.0f);
            const float detuneRatio = std::pow (2.0f, smoothedDetune / 2400.0f);
            oscillator1.setFrequency (currentHz * bend / detuneRatio);
            oscillator2.setFrequency (currentHz * bend * detuneRatio);
            subOscillator.setFrequency (currentHz * bend * (subOctave == 0 ? 1.0f : .5f));
            const float amp = ampEnvelope.getNextSample();
            const float filterEnv = filterEnvelope.getNextSample();
            const float pluckEnv = pluckEnvelope.getNextSample();
            float oscillators = .5f * (oscillator1.next (mainWave) + oscillator2.next (mainWave));
            oscillators = oscillators * .68f + subOscillator.next (dsp::Oscillator::Wave::sine) * smoothedSub * .72f;
            randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
            const float noise = static_cast<float> (randomState & 0xffffu) / 32768.0f - 1.0f;
            const float pickCoefficient = 1 - std::exp (-juce::MathConstants<float>::twoPi * pickTone / static_cast<float> (sr));
            pickState += pickCoefficient * (noise - pickState);
            oscillators += pickState * pluckEnv * pluck * (.4f + velocity * .6f);
            const float punchEnvelope = std::exp (-punchAge * 32.0f);
            punchPhase += juce::MathConstants<float>::twoPi * currentHz * (1.0f + punchEnvelope * 1.4f) / static_cast<float> (sr);
            if (punchPhase > juce::MathConstants<float>::twoPi) punchPhase -= juce::MathConstants<float>::twoPi;
            punchAge += 1.0f / static_cast<float> (sr);
            oscillators += std::sin (punchPhase) * punch * punchEnvelope * .48f;
            const float driven = std::tanh (oscillators * (1 + smoothedDrive * 8)) / (1 + smoothedDrive * 1.35f);
            const float expressiveCutoff = smoothedCutoff * std::pow (2.0f,
                filterEnv * smoothedFilterAmount * 5.0f + pressure * 1.3f);
            cutoffNow = juce::jlimit (35.0f, static_cast<float> (sr * .45), expressiveCutoff);
            filter.setParams (cutoffNow, smoothedResonance);
            float low = filter.processLowpass (driven);
            const float growlCoefficient = 1 - std::exp (-juce::MathConstants<float>::twoPi * smoothedGrowlTone / static_cast<float> (sr));
            const float harmonic = std::tanh (low * (2 + smoothedGrowl * 18)) - std::tanh (low * 2);
            growlState += growlCoefficient * (harmonic - growlState);
            low += growlState * (smoothedGrowl + modWheel * .35f) * .7f;
            const float bodyCoefficient = 1 - std::exp (-juce::MathConstants<float>::twoPi * juce::jlimit (70.0f, 280.0f, currentHz * 2.2f) / static_cast<float> (sr));
            bodyState += bodyCoefficient * (low - bodyState); low += bodyState * body * .72f;
            float mono = low * amp * velocityGain;
            const float dcBlocked = mono - dcInput + outputDcCoefficient() * dcOutput; dcInput = mono; dcOutput = dcBlocked; mono = dcBlocked;
            stereoState += .035f * ((mono - bodyState * amp) - stereoState);
            chorusPhase += 1.7 / sr;
            if (chorusPhase >= juce::MathConstants<double>::twoPi)
                chorusPhase -= juce::MathConstants<double>::twoPi;
            const float chorusDelaySamples = (2.5f + smoothedChorus * (2.5f + 2.0f * std::sin (static_cast<float> (chorusPhase)))) * static_cast<float> (sr) * .001f;
            const int delaySize = static_cast<int> (stereoDelay.size());
            const int delayInt = static_cast<int> (std::floor (chorusDelaySamples));
            const float delayFrac = chorusDelaySamples - static_cast<float> (delayInt);
            int read0 = stereoWrite - delayInt;
            while (read0 < 0) read0 += delaySize;
            int read1 = read0 - 1;
            if (read1 < 0) read1 += delaySize;
            const float delayed = stereoDelay[(size_t) read0] * (1.0f - delayFrac) + stereoDelay[(size_t) read1] * delayFrac;
            stereoDelay[(size_t) stereoWrite] = stereoState;
            if (++stereoWrite >= delaySize) stereoWrite = 0;
            const float side = (stereoState - delayed) * smoothedWidth * .42f;
            const float left = protect ((mono + side) * outputGain);
            const float right = protect ((mono - side) * outputGain);
            buffer.setSample (0, sample, left);
            if (buffer.getNumChannels() > 1) buffer.setSample (1, sample, right);
            peak = juce::jmax (peak, juce::jmax (std::abs (left), std::abs (right)));
            // For the display only: the growl harmonics as they reach the output,
            // so the meter follows the amp envelope and is empty between notes.
            harmonicEnergy = juce::jmax (harmonicEnergy, std::abs (growlState
                * (smoothedGrowl + modWheel * .35f) * .7f * amp * velocityGain * outputGain));
            if (++scopeDivider >= scopeDecimation)
            {
                scopeDivider = 0; const int index = uiScopeWrite.load (std::memory_order_relaxed); uiScopeWrite.store ((index + 1) % scopeSize, std::memory_order_relaxed);   // kept inside the buffer: a count that only grew went negative after 2^31 writes
                uiScope[(size_t) index].store (left);
            }
        }
        lastEnergy = juce::jmax (peak, lastEnergy * .86f); uiEnergy.store (lastEnergy);
        uiHarmonics.store (juce::jmax (harmonicEnergy, uiHarmonics.load() * .88f));
        if (! ampEnvelope.isActive() && ! gateOpen) activeNote = -1;
        uiNote.store (activeNote); uiFundamental.store (activeNote >= 0 ? currentHz : 0); uiPressure.store (pressure);
        uiCutoff.store (cutoffNow, std::memory_order_relaxed);
    }

    void BassProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals; pullParameters(); buffer.clear(); int position = 0;
        for (const auto metadata : midi)
        {
            const int eventSample = juce::jlimit (position, buffer.getNumSamples(), metadata.samplePosition);
            if (eventSample > position) processRange (buffer, position, eventSample - position);
            handleMidi (metadata.getMessage()); position = eventSample;
        }
        if (position < buffer.getNumSamples()) processRange (buffer, position, buffer.getNumSamples() - position);
        midi.clear();
    }

    juce::AudioProcessorEditor* BassProcessor::createEditor() { return new BassEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::BassProcessor(); }
#endif
