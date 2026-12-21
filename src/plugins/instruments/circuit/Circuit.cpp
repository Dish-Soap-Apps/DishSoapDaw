#include "Circuit.h"
#include "core/ParameterId.h"
#include "CircuitEditor.h"
#include "dsp/Waveshaper.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    namespace
    {
        constexpr float twoPi = juce::MathConstants<float>::twoPi;

        float waveFold (float value, float amount) noexcept
        {
            if (amount <= 0.0001f)
                return value;
            const float driven = juce::jlimit (-8.0f, 8.0f, value * (1.0f + amount * 6.0f));
            return dsp::shape (driven, dsp::ShaperType::fold)
                 / (1.0f + amount * 0.55f);
        }
    }

    void CircuitVoice::setCurrentPlaybackSampleRate (double sampleRate)
    {
        juce::SynthesiserVoice::setCurrentPlaybackSampleRate (sampleRate);
        if (sampleRate > 0.0)
        {
            // 0.995 at 48 kHz, and the same corner at any other rate: a fixed
            // 0.995 made the blocker's low cut climb with the sample rate.
            dcCoefficient = (float) std::exp (-juce::MathConstants<double>::twoPi * 38.29 / sampleRate);
            // The nonlinear bend network runs at 2x and averages back to the
            // host rate. This keeps wave folding and feedback faults bright
            // without letting their strongest images dominate the top octave.
            osc1.setSampleRate (sampleRate * 2.0);
            osc2.setSampleRate (sampleRate * 2.0);
            filter.setSampleRate (sampleRate * 2.0);
            envelope.setSampleRate (sampleRate);

            const double osRate = sampleRate * 2.0;
            formant1.makeBandpass (osRate, 800.0f, 4.5f);
            formant2.makeBandpass (osRate, 1800.0f, 5.5f);
            formant3.makeBandpass (osRate, 2700.0f, 6.0f);
            formant1.reset(); formant2.reset(); formant3.reset();

            const int maxStutter = std::max (256, (int) std::ceil (sampleRate * 0.16) + 64);
            stutterBuf.assign ((size_t) maxStutter, 0.0f);
            stutterWrite = stutterRead = stutterValid = 0;
            stutterLatched = false;

            spkHp.makeHighpass (sampleRate, 360.0f, 0.707f);
            spkBox.makePeak (sampleRate, 1450.0f, 2.2f, 7.0f);
            spkPiezo.makePeak (sampleRate, 3100.0f, 2.8f, 5.0f);
            spkLp.makeLowpass (sampleRate, 4600.0f, 0.85f);
            spkHp.reset(); spkBox.reset(); spkPiezo.reset(); spkLp.reset();
        }
    }

    void CircuitVoice::startNote (int midiNote, float noteVelocity,
                                  juce::SynthesiserSound*, int wheel)
    {
        expression.startNote (expressionSource.expressionForChannel (
                                  expressionSource.channelForStartingVoice()), wheel);
        noteHz = (float) juce::MidiMessage::getMidiNoteInHertz (midiNote);
        velocity = noteVelocity;
        randomState = 0x9e3779b9u ^ ((std::uint32_t) midiNote * 0x85ebca6bu)
                                    ^ identitySeed;
        randomCountdown = 0;
        heldRandom = 0.0f;
        contactGain = 1.0f;
        previousBent = dcInput = dcOutput = 0.0f;
        smoothingInitialised = false;
        lfoPhase = 0.0;
        toyPhase1 = toyPhase2 = toyPhase3 = 0.0;
        noteAgeSec = 0.0;
        clockPhase = 0.0;
        clockHeld = 0.0f;
        stutterWrite = stutterRead = stutterValid = 0;
        stutterLatched = false;
        panBasis = (float) ((midiNote * 7 + (int) identitySeed) % 17) / 8.0f - 1.0f;
        osc1.reset();
        osc2.reset();
        filter.reset();
        formant1.reset(); formant2.reset(); formant3.reset();
        spkHp.reset(); spkBox.reset(); spkPiezo.reset(); spkLp.reset();
        envelope.setParameters (params.envelope);
        envelope.noteOn();
    }

    void CircuitVoice::stopNote (float, bool allowTailOff)
    {
        envelope.noteOff();
        if (! allowTailOff)
        {
            envelope.reset();
            clearCurrentNote();
        }
    }

    float CircuitVoice::nextRandom() noexcept
    {
        auto x = randomState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        randomState = x != 0 ? x : 0x6d2b79f5u;
        return (float) (randomState & 0x00ffffffu) / 8388607.5f - 1.0f;
    }

    float CircuitVoice::sourceValue (CircuitSource source, float lfo) const noexcept
    {
        const int sourceIndex = (int) source;
        if (sourceIndex >= (int) CircuitSource::macro1
            && sourceIndex <= (int) CircuitSource::macro8)
            return params.macros[(size_t) (sourceIndex - (int) CircuitSource::macro1)];

        switch (source)
        {
            case CircuitSource::lfo:      return lfo;
            case CircuitSource::velocity: return velocity;
            case CircuitSource::random:   return heldRandom;
            case CircuitSource::modWheel: return expression.modWheel();
            case CircuitSource::pressure: return expression.pressure();
            case CircuitSource::timbre:   return expression.timbre();
            case CircuitSource::off:
            case CircuitSource::macro1:
            case CircuitSource::macro2:
            case CircuitSource::macro3:
            case CircuitSource::macro4:
            case CircuitSource::macro5:
            case CircuitSource::macro6:
            case CircuitSource::macro7:
            case CircuitSource::macro8:   return 0.0f;
        }
    }

    CircuitVoice::BendValues CircuitVoice::evaluateRoutes (float lfo) const noexcept
    {
        BendValues values;
        values.sag = params.sag;
        values.jitter = params.jitter;
        values.bits = params.bits;
        values.contact = params.contact;
        values.feedback = params.feedback;
        values.fold = params.fold;

        for (const auto& route : params.routes)
        {
            const float modulation = sourceValue (route.source, lfo) * route.amount;
            switch (route.destination)
            {
                case CircuitDestination::pitch:         values.pitchSemitones += modulation * 24.0f; break;
                case CircuitDestination::oscillatorMix: values.oscillatorMix += modulation; break;
                case CircuitDestination::cutoff:        values.cutoffOctaves += modulation * 5.0f; break;
                case CircuitDestination::resonance:     values.resonance += modulation * 0.65f; break;
                case CircuitDestination::sag:           values.sag += modulation; break;
                case CircuitDestination::jitter:        values.jitter += modulation; break;
                case CircuitDestination::bits:          values.bits += modulation; break;
                case CircuitDestination::contact:       values.contact += modulation; break;
                case CircuitDestination::feedback:      values.feedback += modulation; break;
                case CircuitDestination::fold:          values.fold += modulation; break;
                case CircuitDestination::off:            break;
            }
        }

        if (params.shortCircuit)
        {
            values.sag = juce::jmax (values.sag, 0.72f);
            values.jitter = juce::jmax (values.jitter, 0.62f);
            values.bits = juce::jmax (values.bits, 0.58f);
            values.contact = juce::jmax (values.contact, 0.34f);
            values.feedback = juce::jmax (values.feedback, 0.68f);
            values.fold = juce::jmax (values.fold, 0.72f);
        }

        values.oscillatorMix = juce::jlimit (-1.0f, 1.0f, values.oscillatorMix);
        values.resonance = juce::jlimit (-1.0f, 1.0f, values.resonance);
        values.sag = juce::jlimit (0.0f, 1.0f, values.sag);
        values.jitter = juce::jlimit (0.0f, 1.0f, values.jitter);
        values.bits = juce::jlimit (0.0f, 1.0f, values.bits);
        values.contact = juce::jlimit (0.0f, 1.0f, values.contact);
        values.feedback = juce::jlimit (0.0f, 0.92f, values.feedback);
        values.fold = juce::jlimit (0.0f, 1.0f, values.fold);
        return values;
    }

    void CircuitVoice::renderNextBlock (juce::AudioBuffer<float>& output, int start, int numSamples)
    {
        if (! envelope.isActive() || getSampleRate() <= 0.0)
            return;

        envelope.setParameters (params.envelope);
        const double lfoIncrement = (double) params.lfoRateHz / getSampleRate();
        // The supply recovers from a change in sag over about half a second.
        const float sagRecovery = 1.0f - std::exp (-1.0f / (0.5f * (float) getSampleRate()));

        float lastLfo = 0.0f;       // for the editor's route meters
        for (int sample = start; sample < start + numSamples; ++sample)
        {
            if (--randomCountdown <= 0)
            {
                heldRandom = nextRandom();
                randomCountdown = 64;
            }

            const float lfo = std::sin ((float) lfoPhase * twoPi);
            lastLfo = lfo;
            lfoPhase += lfoIncrement;
            if (lfoPhase >= 1.0)
                lfoPhase -= 1.0;

            const auto targetBend = evaluateRoutes (lfo);
            if (! smoothingInitialised)
            {
                smoothedBend = targetBend;
                settledSag = targetBend.sag;
                smoothingInitialised = true;
            }
            else
            {
                const float coefficient = params.shortCircuit ? 0.055f : 0.018f;
                auto smooth = [coefficient] (float& current, float target)
                {
                    current += (target - current) * coefficient;
                };
                smooth (smoothedBend.pitchSemitones, targetBend.pitchSemitones);
                smooth (smoothedBend.oscillatorMix, targetBend.oscillatorMix);
                smooth (smoothedBend.cutoffOctaves, targetBend.cutoffOctaves);
                smooth (smoothedBend.resonance, targetBend.resonance);
                smooth (smoothedBend.sag, targetBend.sag);
                smooth (smoothedBend.jitter, targetBend.jitter);
                smooth (smoothedBend.bits, targetBend.bits);
                smooth (smoothedBend.contact, targetBend.contact);
                smooth (smoothedBend.feedback, targetBend.feedback);
                smooth (smoothedBend.fold, targetBend.fold);
            }
            const auto& bend = smoothedBend;
            settledSag += (bend.sag - settledSag) * sagRecovery;
            const float pitchSemitones = expression.pitchBendSemitones()
                                       + bend.pitchSemitones
                                       + heldRandom * bend.jitter * 1.25f;
            // Only a change in sag droops the pitch. A steady sag would hold every
            // note flat (1.5 semitones under Short), so the note settles back on its
            // written pitch; the darker, softer tone below stays with the sag.
            const float sagRatio = (1.0f - bend.sag * 0.115f) / (1.0f - settledSag * 0.115f);
            const float frequency = juce::jlimit (10.0f, (float) getSampleRate() * 0.42f,
                noteHz * sagRatio * std::pow (2.0f, pitchSemitones / 12.0f));
            const float detuneRatio = std::pow (2.0f, params.tuneCents / 1200.0f);
            osc1.setFrequency (frequency);
            osc2.setFrequency (frequency * detuneRatio);

            const float oscillatorMix = juce::jlimit (0.0f, 1.0f,
                params.oscillatorMix + bend.oscillatorMix);
            const int bitDepth = juce::jlimit (3, 16,
                16 - (int) std::round (bend.bits * 13.0f));
            const float quantisation = (float) (1u << (unsigned int) (bitDepth - 1));
            const float env = envelope.getNextSample();
            const float cutoff = params.cutoff
                               * std::pow (2.0f, bend.cutoffOctaves
                                    + env * params.envelopeAmount * 4.0f
                                    + params.touchX * 0.65f)
                               * (1.0f - bend.sag * 0.82f);
            filter.setParams (cutoff, juce::jlimit (0.0f, 1.0f,
                params.resonance + bend.resonance));

            const int toyMode = juce::jlimit (0, 6, params.toyVoice);
            const double hostSr = getSampleRate();
            const double osRate = hostSr * 2.0;
            const float effClock   = juce::jlimit (0.0f, 1.0f, params.clockStarve + params.touchX * 0.78f + (params.shortCircuit ? 0.42f : 0.0f));
            const float effPinBend = juce::jlimit (0.0f, 1.0f, params.pinBend     + params.touchY * 0.72f + (params.shortCircuit ? 0.36f : 0.0f));
            const float effStutter = juce::jlimit (0.0f, 1.0f, params.stutter     + params.touchY * 0.60f);

            // Update vocal/speech formant filters once per host sample when active.
            if (toyMode == 1) // Kitty Meow: dynamic m-ee-aa-oo formant contour
            {
                const float speed = 0.65f + oscillatorMix * 1.4f;
                const float t = (float) noteAgeSec * speed;
                const float sizeScale = std::pow (2.0f, (params.tuneCents * 0.01f + params.touchX * 0.45f) * 0.5f);
                float f1, f2;
                if (t < 0.055f)
                {
                    const float u = t / 0.055f;
                    f1 = 360.0f + (520.0f - 360.0f) * u;
                    f2 = 1150.0f + (2420.0f - 1150.0f) * u;
                }
                else if (t < 0.19f)
                {
                    const float u = (t - 0.055f) / 0.135f;
                    f1 = 520.0f + (840.0f - 520.0f) * u;
                    f2 = 2420.0f + (1520.0f - 2420.0f) * u;
                }
                else
                {
                    const float u = std::min (1.0f, (t - 0.19f) / 0.28f);
                    f1 = 840.0f + (450.0f - 840.0f) * u;
                    f2 = 1520.0f + (960.0f - 1520.0f) * u;
                }
                const float maxF = (float) (osRate * 0.40);
                formant1.makeBandpass (osRate, juce::jlimit (120.0f, maxF, f1 * sizeScale), 4.8f);
                formant2.makeBandpass (osRate, juce::jlimit (220.0f, maxF, f2 * sizeScale), 6.2f);
            }
            else if (toyMode == 5) // Speak & Bend: 5-vowel LPC formant morpher
            {
                static constexpr float vF1[5] { 730.0f, 290.0f, 400.0f, 570.0f, 320.0f };
                static constexpr float vF2[5] { 1090.0f, 2290.0f, 1990.0f, 840.0f, 870.0f };
                static constexpr float vF3[5] { 2440.0f, 3010.0f, 2550.0f, 2410.0f, 2240.0f };
                const float pos = juce::jlimit (0.0f, 1.0f, oscillatorMix + params.touchX * 0.55f) * 4.0f;
                const int idx = juce::jlimit (0, 3, (int) pos);
                const float frac = pos - (float) idx;
                const float shift = std::pow (2.0f, params.tuneCents / 120.0f);
                const float maxF = (float) (osRate * 0.40);
                formant1.makeBandpass (osRate, juce::jlimit (140.0f, maxF, (vF1[idx] + (vF1[idx + 1] - vF1[idx]) * frac) * shift), 5.2f);
                formant2.makeBandpass (osRate, juce::jlimit (300.0f, maxF, (vF2[idx] + (vF2[idx + 1] - vF2[idx]) * frac) * shift), 6.8f);
                formant3.makeBandpass (osRate, juce::jlimit (600.0f, maxF, (vF3[idx] + (vF3[idx + 1] - vF3[idx]) * frac) * shift), 7.5f);
            }
            noteAgeSec += 1.0 / hostSr;

            float signal = 0.0f;
            const double osInc = (double) frequency / osRate;
            const double osInc2 = (double) (frequency * detuneRatio) / osRate;
            for (int oversample = 0; oversample < 2; ++oversample)
            {
                const float rawO1 = osc1.next (params.osc1Wave);
                const float rawO2 = osc2.next (params.osc2Wave);
                float highRate = 0.0f;

                if (toyMode == 0)
                {
                    highRate = rawO1 * (1.0f - oscillatorMix) + rawO2 * oscillatorMix;
                }
                else if (toyMode == 1) // Kitty Meow
                {
                    const float buzz = rawO1 * 0.72f + rawO2 * 0.28f;
                    const float f1Out = formant1.process (buzz) * 2.1f;
                    const float f2Out = formant2.process (buzz) * 1.65f;
                    highRate = (f1Out + f2Out) * 0.55f + buzz * 0.12f;
                }
                else if (toyMode == 2) // Toy Piano / Chime
                {
                    const float t = (float) noteAgeSec;
                    const float body = (float) std::sin (toyPhase1 * twoPi);
                    const float tine1 = (float) std::sin (toyPhase2 * twoPi) * std::exp (-t * 7.5f) * (0.28f + 0.45f * oscillatorMix);
                    const float tine2 = (float) std::sin (toyPhase3 * twoPi) * std::exp (-t * 16.0f) * (0.16f + 0.35f * oscillatorMix);
                    const float clack = rawO2 * std::exp (-t * 110.0f) * 0.35f;
                    highRate = (body * 0.68f + tine1 + tine2 + clack) * 0.85f;
                    toyPhase1 += osInc;        if (toyPhase1 >= 1.0) toyPhase1 -= 1.0;
                    toyPhase2 += osInc * 2.756; if (toyPhase2 >= 1.0) toyPhase2 -= 1.0;
                    toyPhase3 += osInc * 5.404; if (toyPhase3 >= 1.0) toyPhase3 -= 1.0;
                }
                else if (toyMode == 3) // Cheap 2-op Toy FM (Casio/PSS style)
                {
                    static constexpr double fmRatios[4] { 1.0, 2.0, 3.0, 4.0 };
                    const double ratio = fmRatios[juce::jlimit (0, 3, (int) params.osc1Wave)];
                    const float modDecay = 0.35f + 0.65f * std::exp (-(float) noteAgeSec * 4.5f);
                    const float index = (0.4f + oscillatorMix * 4.8f) * modDecay;
                    const float mod = (float) std::sin (toyPhase2 * twoPi);
                    const float car = (float) std::sin (toyPhase1 * twoPi + (double) (index * mod));
                    // Subtle 8-bit toy DAC character built into Cheap FM.
                    highRate = std::round (car * 64.0f) / 64.0f * 0.9f;
                    toyPhase1 += osInc;         if (toyPhase1 >= 1.0) toyPhase1 -= 1.0;
                    toyPhase2 += osInc2 * ratio; if (toyPhase2 >= 1.0) toyPhase2 -= 1.0;
                }
                else if (toyMode == 4) // Plastic Organ (divide-down toy reed)
                {
                    const float f0 = (float) std::sin (toyPhase1 * twoPi);
                    const float f2 = (float) std::sin (toyPhase1 * 2.0 * twoPi);
                    const float f3 = (float) std::sin (toyPhase1 * 3.0 * twoPi);
                    const float f5 = (float) std::sin (toyPhase1 * 5.0 * twoPi);
                    const float reed = std::tanh ((f0 * 0.7f + f2 * 0.42f + f3 * 0.55f + f5 * 0.32f) * (1.1f + oscillatorMix * 1.4f));
                    highRate = reed * (1.0f - oscillatorMix * 0.35f) + rawO2 * oscillatorMix * 0.35f;
                    toyPhase1 += osInc; if (toyPhase1 >= 1.0) toyPhase1 -= 1.0;
                }
                else if (toyMode == 5) // Speak & Bend (3-formant robot speech)
                {
                    const float glottal = rawO1 * 0.8f + rawO2 * 0.2f + heldRandom * 0.08f;
                    const float s1 = formant1.process (glottal) * 2.0f;
                    const float s2 = formant2.process (glottal) * 1.6f;
                    const float s3 = formant3.process (glottal) * 1.2f;
                    highRate = (s1 + s2 + s3) * 0.45f;
                }
                else // 6: Toy Brass / Strings
                {
                    const float lip = 1.0f - 0.45f * std::exp (-(float) noteAgeSec * 14.0f);
                    const float horn = std::tanh ((rawO1 * 0.65f + rawO2 * 0.55f) * (1.15f + oscillatorMix * 1.5f)) * lip;
                    highRate = horn * 0.85f;
                }

                highRate += previousBent * bend.feedback * 0.88f;
                highRate = waveFold (highRate, bend.fold);

                // Authentic 8-bit ROM Data-Bus Pin Short (bitwise XOR cross-wired to osc2).
                if (effPinBend > 0.001f)
                {
                    const int s8 = juce::jlimit (-127, 127, (int) std::round (juce::jlimit (-1.0f, 1.0f, highRate) * 127.0f));
                    const unsigned int pinBits = (unsigned int) juce::jlimit (1, 127, (int) std::round (effPinBend * 96.0f));
                    const unsigned int cross = (unsigned int) juce::jlimit (0, 255, (int) std::round ((rawO2 * 0.5f + 0.5f) * 255.0f));
                    const unsigned int mask = (pinBits & cross) & 0x7fu;
                    const int bent8 = (int) (std::int8_t) ((std::uint8_t) s8 ^ (std::uint8_t) mask);
                    const float bentFloat = (float) bent8 / 127.0f;
                    highRate += effPinBend * (bentFloat - highRate);
                }

                highRate = std::round (highRate * quantisation) / quantisation;
                previousBent = juce::jlimit (-1.4f, 1.4f, highRate);
                signal += filter.processLowpass (highRate);
            }
            signal *= 0.5f;

            // Master Clock Starve: sample-and-hold DAC underclocking (30 kHz -> 700 Hz).
            if (effClock > 0.001f)
            {
                const double targetRate = 30000.0 * std::pow (700.0 / 30000.0, (double) effClock);
                clockPhase += targetRate / hostSr;
                if (clockPhase >= 1.0)
                {
                    clockPhase -= std::floor (clockPhase);
                    clockHeld = signal;
                }
                const float blend = std::min (1.0f, effClock * 3.0f);
                signal += blend * (clockHeld - signal);
            }
            else
            {
                clockHeld = signal;
                clockPhase = 0.0;
            }

            // ROM Address-Line Micro-Loop Freeze (stutter slice repeater).
            if (! stutterBuf.empty())
            {
                const int bufSize = (int) stutterBuf.size();
                if (effStutter > 0.005f)
                {
                    const int desiredLen = juce::jlimit (
                        std::max (32, (int) (hostSr * 0.006)),
                        std::min (bufSize - 4, (int) (hostSr * 0.14)),
                        (int) (hostSr * (0.135 - 0.125 * std::pow ((double) effStutter, 0.7))));
                    if (! stutterLatched)
                    {
                        // Always capture a fresh slice of the live note before latching the loop.
                        stutterBuf[(size_t) stutterWrite] = signal;
                        stutterWrite = (stutterWrite + 1) % bufSize;
                        stutterValid = std::min (bufSize - 4, stutterValid + 1);
                        if (stutterValid >= desiredLen)
                        {
                            stutterLen = desiredLen;
                            stutterRead = (stutterWrite - stutterLen + bufSize) % bufSize;
                            stutterLatched = true;
                        }
                    }
                    else
                    {
                        stutterLen = std::min (desiredLen, std::max (32, stutterValid));
                        const int loopStart = (stutterWrite - stutterLen + bufSize) % bufSize;
                        const float looped = stutterBuf[(size_t) stutterRead];
                        const int posInLoop = (stutterRead - loopStart + bufSize) % bufSize;
                        float xfade = 1.0f;
                        constexpr int fadeLen = 24;
                        if (posInLoop < fadeLen)
                            xfade = (float) posInLoop / (float) fadeLen;
                        else if (stutterLen - posInLoop < fadeLen)
                            xfade = (float) (stutterLen - posInLoop) / (float) fadeLen;
                        const float wet = looped * (0.25f + 0.75f * xfade);
                        const float mix = std::min (1.0f, effStutter * 2.5f);
                        signal += mix * (wet - signal);
                        stutterRead = (stutterRead + 1) % bufSize;
                        if (((stutterRead - loopStart + bufSize) % bufSize) >= stutterLen)
                            stutterRead = loopStart;
                    }
                }
                else
                {
                    stutterBuf[(size_t) stutterWrite] = signal;
                    stutterWrite = (stutterWrite + 1) % bufSize;
                    stutterValid = std::min (bufSize - 4, stutterValid + 1);
                    stutterLatched = false;
                }
            }

            // Tiny 2-inch plastic toy speaker resonance.
            if (params.speaker > 0.001f)
            {
                float spk = spkHp.process (signal);
                spk = spkBox.process (spk);
                spk = spkPiezo.process (spk);
                spk = spkLp.process (spk);
                spk = std::tanh (spk * (1.0f + params.speaker * 0.9f)) * 0.82f;
                signal += params.speaker * (spk - signal);
            }

            const float contactChance = bend.contact * bend.contact;
            const float contactTarget = std::abs (heldRandom) > 1.0f - contactChance * 0.72f
                                      ? 0.025f : 1.0f;
            contactGain += (contactTarget - contactGain) * 0.018f;
            signal *= contactGain * (1.0f - bend.sag * 0.24f);

            // Circuit bends can generate a DC component. A one-pole blocker
            // keeps that creative asymmetry out of speakers and later inserts.
            const float blocked = signal - dcInput + dcCoefficient * dcOutput;
            dcInput = signal;
            dcOutput = blocked;
            signal = blocked * env * velocity * params.level;
            if (! std::isfinite (signal))
                signal = previousBent = dcInput = dcOutput = 0.0f;

            const float pan = panBasis * params.stereoWidth;
            if (output.getNumChannels() == 1)
                output.addSample (0, sample, signal);
            else if (output.getNumChannels() > 1)
            {
                output.addSample (0, sample, signal * std::sqrt (1.0f - pan));
                output.addSample (1, sample, signal * std::sqrt (1.0f + pan));
                for (int channel = 2; channel < output.getNumChannels(); ++channel)
                    output.addSample (channel, sample, signal);
            }

            if (! envelope.isActive())
            {
                clearCurrentNote();
                break;
            }
        }

        // Report this voice's sources for the editor, unless a voice started
        // after this one has already reported in this block.
        if (sourceTap != nullptr
            && (sourceTap->voice == nullptr || sourceTap->voice == this
                || sourceTap->voice->wasStartedBefore (*this)))
        {
            sourceTap->voice = this;
            for (int source = (int) CircuitSource::lfo; source < CircuitSourceTap::numSources; ++source)
                sourceTap->values[(size_t) source] = sourceValue ((CircuitSource) source, lastLfo);
        }
    }

    APVTS::ParameterLayout CircuitProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        const StringArray waves { "Saw", "Square", "Triangle", "Sine" };

        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "osc1", 1 }, "Oscillator 1", waves, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "osc2", 1 }, "Oscillator 2", waves, 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tune", 1 }, "Oscillator 2 Tune",
                    NormalisableRange<float> (-50.0f, 50.0f, 0.1f), 7.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "oscmix", 1 }, "Oscillator Mix",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.45f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "cutoff", 1 }, "Cutoff",
                    NormalisableRange<float> (20.0f, 18000.0f, 1.0f, 0.28f), 5200.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "resonance", 1 }, "Resonance",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.22f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "envamount", 1 }, "Envelope Amount",
                    NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.35f));

        auto envelopeParameter = [&result] (const char* id, const char* name,
                                            float initial, float maximum)
        {
            NormalisableRange<float> range (0.0f, maximum, 0.001f, 0.38f);
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { id, 1 }, name, range, initial));
        };
        envelopeParameter ("attack", "Attack", 0.008f, 4.0f);
        envelopeParameter ("decay", "Decay", 0.22f, 4.0f);
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "sustain", 1 }, "Sustain",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.72f));
        envelopeParameter ("release", "Release", 0.28f, 6.0f);

        for (const auto& parameter : std::array<std::pair<const char*, const char*>, 6> {{
                 { "sag", "Voltage Sag" }, { "jitter", "Clock Jitter" },
                 { "bits", "Data Rot" }, { "contact", "Loose Contact" },
                 { "feedback", "Feedback" }, { "fold", "Wave Fold" } }})
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { parameter.first, 1 }, parameter.second,
                NormalisableRange<float> (0.0f, juce::String (parameter.first) == "feedback" ? 0.92f : 1.0f,
                                            0.001f), 0.0f));

        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "lforate", 1 }, "LFO Rate",
                    NormalisableRange<float> (0.03f, 18.0f, 0.01f, 0.35f), 0.7f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Stereo Width",
                    NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.55f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Output Level",
                    NormalisableRange<float> (0.0f, 0.7f, 0.001f), 0.088f));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "short", 1 }, "Short Circuit", false));

        for (int macro = 1; macro <= 8; ++macro)
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { "macro" + String (macro), 1 }, "Mystery " + String (macro),
                NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));

        const auto sources = sourceNames();
        const auto destinations = destinationNames();
        constexpr int defaultDestinations[] { 5, 6, 7, 8, 9, 10, 1, 3 };
        for (int route = 1; route <= 8; ++route)
        {
            const auto number = String (route);
            result.add (std::make_unique<AudioParameterChoice> (
                ParameterID { "route" + number + "src", 1 }, "Route " + number + " Source",
                sources, route));
            result.add (std::make_unique<AudioParameterChoice> (
                ParameterID { "route" + number + "dst", 1 }, "Route " + number + " Destination",
                destinations, defaultDestinations[route - 1]));
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { "route" + number + "amt", 1 }, "Route " + number + " Amount",
                NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.72f));
        }

        // Appended toy-keyboard voices and hardware circuit-bending mods
        // (preserving all legacy parameter indices and normalized choices).
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "toyvoice", 1 }, "Toy Voice",
            StringArray { "Classic Dual", "Kitty Meow", "Toy Piano", "Cheap FM",
                          "Plastic Organ", "Speak & Bend", "Toy Brass" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "clock", 1 }, "Clock Starve",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "pinbend", 1 }, "Pin Short",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stutter", 1 }, "Loop Freeze",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "speaker", 1 }, "Toy Speaker",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "touchx", 1 }, "Body Contact X",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "touchy", 1 }, "Body Contact Y",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        return result;
    }

    juce::StringArray CircuitProcessor::sourceNames()
    {
        return { "Off", "Mystery 1", "Mystery 2", "Mystery 3", "Mystery 4",
                 "Mystery 5", "Mystery 6", "Mystery 7", "Mystery 8",
                 "LFO", "Velocity", "Random Voltage", "Mod Wheel", "Pressure", "Timbre (CC74)" };
    }

    juce::StringArray CircuitProcessor::destinationNames()
    {
        return { "Off", "Pitch", "Oscillator Mix", "Cutoff", "Resonance", "Voltage Sag",
                 "Clock Jitter", "Data Rot", "Loose Contact", "Feedback", "Wave Fold" };
    }

    CircuitProcessor::CircuitProcessor()
        : PluginBase ("Dish Soap Circuit", layout(), true)
    {
        synth.addSound (new CircuitSound());
        for (int voice = 0; voice < 12; ++voice)
        {
            auto* created = new CircuitVoice (params, synth,
                0xc2b2ae35u * (std::uint32_t) (voice + 1));
            created->setSourceTap (&sourceTap);
            synth.addVoice (created);
        }

        auto preset = [] (juce::String name,
                          std::initializer_list<std::pair<juce::String, float>> values)
        {
            return FactoryPreset { std::move (name), { values.begin(), values.end() } };
        };
        auto route = [] (FactoryPreset patch, int slot, int source, int destination, float amount)
        {
            const auto number = juce::String (juce::jlimit (1, 8, slot));
            patch.values.push_back ({ "route" + number + "src", (float) source });
            patch.values.push_back ({ "route" + number + "dst", (float) destination });
            patch.values.push_back ({ "route" + number + "amt", amount });
            return patch;
        };

        factoryPresets = {
            preset ("Init Circuit", {}),
            preset ("Toy: Pocket Arcade", { { "osc1", 1 }, { "osc2", 2 }, { "tune", 12 },
                    { "cutoff", 7200 }, { "bits", .24f }, { "macro3", .36f }, { "release", .12f } }),
            preset ("Toy: Haunted Calculator", { { "osc1", 1 }, { "osc2", 3 }, { "tune", -17 },
                    { "cutoff", 2600 }, { "jitter", .18f }, { "contact", .12f },
                    { "macro2", .34f }, { "macro4", .28f } }),
            preset ("Bass: Melted Battery", { { "osc1", 0 }, { "osc2", 1 }, { "tune", -8 },
                    { "cutoff", 640 }, { "resonance", .38f }, { "sag", .42f },
                    { "fold", .30f }, { "macro1", .34f }, { "level", 0.104f } }),
            preset ("Bass: Data Sub", { { "osc1", 3 }, { "osc2", 1 }, { "oscmix", .2f },
                    { "cutoff", 520 }, { "bits", .40f }, { "feedback", .16f },
                    { "attack", .002f }, { "release", .14f }, { "level", 0.110f } }),
            preset ("Lead: Wet Robot", { { "osc1", 1 }, { "osc2", 0 }, { "tune", 9 },
                    { "cutoff", 4300 }, { "resonance", .42f }, { "jitter", .12f },
                    { "fold", .22f }, { "macro6", .34f }, { "macro8", .20f } }),
            preset ("Lead: Bent Brass", { { "osc1", 0 }, { "osc2", 1 }, { "tune", 5 },
                    { "cutoff", 1350 }, { "envamount", .82f }, { "attack", .045f },
                    { "decay", .38f }, { "sustain", .55f }, { "fold", .18f } }),
            preset ("Pad: Broken Choir", { { "osc1", 2 }, { "osc2", 3 }, { "tune", 14 },
                    { "cutoff", 3100 }, { "attack", .72f }, { "release", 1.8f },
                    { "jitter", .09f }, { "contact", .08f }, { "macro2", .22f } }),
            preset ("Pad: Feedback Garden", { { "osc1", 2 }, { "osc2", 0 }, { "tune", 19 },
                    { "cutoff", 1800 }, { "attack", .45f }, { "release", 2.2f },
                    { "feedback", .44f }, { "fold", .18f }, { "macro5", .24f } }),
            preset ("FX: Loose Wire", { { "contact", .48f }, { "jitter", .38f },
                    { "bits", .32f }, { "lforate", 5.2f }, { "macro4", .56f } }),
            preset ("FX: Dusty Toybox", { { "osc1", 2 }, { "osc2", 1 }, { "tune", -22 },
                    { "cutoff", 1700 }, { "sag", .28f }, { "bits", .46f },
                    { "contact", .18f }, { "fold", .24f } }),
            preset ("FX: Short Notice", { { "short", 1 }, { "cutoff", 8600 },
                    { "resonance", .52f }, { "level", 0.066f } }),
            route (preset ("Motion: Random Telephone", { { "osc1", 1 }, { "osc2", 3 },
                    { "cutoff", 2300 }, { "resonance", .48f }, { "bits", .22f },
                    { "lforate", 3.6f } }), 1, (int) CircuitSource::random,
                    (int) CircuitDestination::pitch, .16f),
            route (preset ("Motion: Null Modem", { { "osc1", 1 }, { "osc2", 1 },
                    { "cutoff", 5800 }, { "bits", .58f }, { "jitter", .25f },
                    { "fold", .52f }, { "lforate", 8.4f } }), 1, (int) CircuitSource::lfo,
                    (int) CircuitDestination::oscillatorMix, .92f),
            preset ("Toy: Bubble Console", { { "osc1", 2 }, { "osc2", 1 }, { "tune", 19 },
                    { "cutoff", 6200 }, { "bits", .18f }, { "fold", .12f },
                    { "width", .50f }, { "attack", .002f }, { "release", .20f } }),
            preset ("Toy: Bent Music Box", { { "osc1", 3 }, { "osc2", 2 }, { "tune", 12 },
                    { "cutoff", 9800 }, { "envamount", .65f }, { "decay", .55f },
                    { "sustain", .15f }, { "release", 1.10f }, { "jitter", .06f },
                    { "contact", .08f }, { "width", .70f } }),
            preset ("Toy: Cracked Handheld", { { "osc1", 1 }, { "osc2", 1 }, { "tune", -31 },
                    { "cutoff", 3800 }, { "bits", .63f }, { "fold", .25f },
                    { "width", .25f }, { "release", .10f } }),
            preset ("Bass: Brownout Mono", { { "osc1", 0 }, { "osc2", 1 }, { "tune", -12 },
                    { "oscmix", .25f }, { "cutoff", 480 }, { "resonance", .32f },
                    { "sag", .55f }, { "feedback", .18f }, { "width", 0.0f }, { "level", 0.107f } }),
            preset ("Bass: Folded Reese", { { "osc1", 0 }, { "osc2", 0 }, { "tune", 21 },
                    { "cutoff", 730 }, { "resonance", .30f }, { "fold", .48f },
                    { "feedback", .22f }, { "width", .85f }, { "level", 0.099f } }),
            preset ("Bass: Rubber Short", { { "osc1", 2 }, { "osc2", 1 }, { "tune", 7 },
                    { "cutoff", 880 }, { "envamount", .72f }, { "decay", .24f },
                    { "sustain", .30f }, { "release", .12f }, { "fold", .34f }, { "width", .15f } }),
            route (preset ("Lead: Neon Probe", { { "osc1", 0 }, { "osc2", 2 }, { "tune", 14 },
                    { "cutoff", 6500 }, { "resonance", .35f }, { "jitter", .10f },
                    { "width", .65f }, { "release", .35f } }), 1, (int) CircuitSource::pressure,
                    (int) CircuitDestination::cutoff, .42f),
            preset ("Lead: Arc Welder", { { "osc1", 0 }, { "osc2", 1 }, { "tune", 11 },
                    { "cutoff", 3400 }, { "resonance", .52f }, { "fold", .56f },
                    { "feedback", .20f }, { "width", .40f }, { "level", 0.080f } }),
            route (preset ("Lead: Dial-Up Scream", { { "osc1", 1 }, { "osc2", 3 }, { "tune", 37 },
                    { "cutoff", 7200 }, { "resonance", .62f }, { "bits", .28f },
                    { "jitter", .21f }, { "width", .55f } }), 1, (int) CircuitSource::modWheel,
                    (int) CircuitDestination::pitch, .09f),
            route (preset ("Keys: Wobbly EP", { { "osc1", 3 }, { "osc2", 2 }, { "tune", 8 },
                    { "cutoff", 4200 }, { "envamount", .55f }, { "attack", .005f },
                    { "decay", .75f }, { "sustain", .28f }, { "release", .80f },
                    { "jitter", .045f }, { "width", .72f } }), 1, (int) CircuitSource::velocity,
                    (int) CircuitDestination::cutoff, .30f),
            preset ("Keys: Broken Organ", { { "osc1", 1 }, { "osc2", 1 }, { "tune", 12 },
                    { "oscmix", .35f }, { "cutoff", 5600 }, { "resonance", .12f },
                    { "sag", .15f }, { "jitter", .055f }, { "sustain", .90f },
                    { "release", .25f }, { "width", .80f } }),
            route (preset ("Pluck: Copper Rain", { { "osc1", 2 }, { "osc2", 0 }, { "tune", 19 },
                    { "cutoff", 3600 }, { "envamount", 1.0f }, { "attack", .001f },
                    { "decay", .16f }, { "sustain", 0.0f }, { "release", .30f },
                    { "fold", .22f }, { "width", 1.0f } }), 1, (int) CircuitSource::random,
                    (int) CircuitDestination::cutoff, .28f),
            route (preset ("Pad: CRT Aurora", { { "osc1", 2 }, { "osc2", 0 }, { "tune", 13 },
                    { "cutoff", 2400 }, { "attack", 1.20f }, { "decay", 1.0f },
                    { "sustain", .75f }, { "release", 2.80f }, { "jitter", .055f },
                    { "fold", .16f }, { "width", 1.0f }, { "lforate", .18f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::oscillatorMix, .40f),
            preset ("Pad: Corroded Tape", { { "osc1", 0 }, { "osc2", 2 }, { "tune", -11 },
                    { "cutoff", 1200 }, { "attack", .65f }, { "release", 2.40f },
                    { "sag", .25f }, { "contact", .12f }, { "feedback", .22f }, { "width", .85f } }),
            route (preset ("Pad: Slow Sparks", { { "osc1", 3 }, { "osc2", 1 }, { "tune", 24 },
                    { "cutoff", 4200 }, { "attack", 1.50f }, { "release", 3.40f },
                    { "bits", .16f }, { "contact", .18f }, { "width", 1.0f } }),
                    1, (int) CircuitSource::random, (int) CircuitDestination::fold, .35f),
            route (preset ("Motion: BIOS Drift", { { "osc1", 2 }, { "osc2", 2 }, { "tune", 7 },
                    { "cutoff", 2700 }, { "jitter", .11f }, { "lforate", .18f },
                    { "width", .60f }, { "attack", .22f }, { "release", .90f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::pitch, .025f),
            route (route (preset ("Motion: Voltage Swarm", { { "osc1", 0 }, { "osc2", 1 }, { "tune", 16 },
                    { "cutoff", 1900 }, { "resonance", .40f }, { "sag", .22f },
                    { "jitter", .20f }, { "lforate", 6.20f }, { "width", .90f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::cutoff, .48f),
                    2, (int) CircuitSource::random, (int) CircuitDestination::contact, .30f),
            route (preset ("FX: Emergency Broadcast", { { "osc1", 1 }, { "osc2", 0 }, { "tune", 28 },
                    { "cutoff", 3200 }, { "resonance", .50f }, { "bits", .42f },
                    { "contact", .30f }, { "fold", .38f }, { "width", .90f } }),
                    1, (int) CircuitSource::random, (int) CircuitDestination::pitch, .22f),
            // -- Authentic Circuit-Bent Toy Keyboard showcase presets (appended after legacy 0..31) --
            preset ("Kitty: Classic Meow", { { "toyvoice", 1 }, { "osc1", 0 }, { "osc2", 1 }, { "tune", 4 },
                    { "oscmix", .42f }, { "cutoff", 7600 }, { "resonance", .24f }, { "attack", .012f },
                    { "decay", .42f }, { "sustain", .62f }, { "release", .32f }, { "speaker", .45f }, { "level", 0.145f } }),
            route (preset ("Kitty: Bent Pedal Meow", { { "toyvoice", 1 }, { "osc1", 0 }, { "osc2", 1 }, { "tune", 11 },
                    { "oscmix", .52f }, { "cutoff", 6400 }, { "resonance", .36f }, { "clock", .34f },
                    { "pinbend", .26f }, { "sag", .18f }, { "speaker", .35f }, { "lforate", 2.4f }, { "level", 0.140f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::oscillatorMix, .45f),
            preset ("Toy: Casio SK-1 Stutter", { { "toyvoice", 2 }, { "osc1", 3 }, { "osc2", 1 }, { "tune", 6 },
                    { "oscmix", .62f }, { "cutoff", 8800 }, { "decay", .55f }, { "sustain", .25f },
                    { "release", .50f }, { "clock", .28f }, { "stutter", .46f }, { "speaker", .40f }, { "level", 0.135f } }),
            preset ("Toy: Dying Battery Piano", { { "toyvoice", 2 }, { "osc1", 2 }, { "osc2", 1 }, { "tune", 9 },
                    { "oscmix", .48f }, { "cutoff", 5400 }, { "sag", .45f }, { "jitter", .16f },
                    { "clock", .22f }, { "contact", .14f }, { "speaker", .68f }, { "release", .75f }, { "level", 0.145f } }),
            preset ("Toy: Yamaha PSS Cheap FM", { { "toyvoice", 3 }, { "osc1", 1 }, { "osc2", 2 }, { "tune", 7 },
                    { "oscmix", .55f }, { "cutoff", 7800 }, { "decay", .48f }, { "sustain", .42f },
                    { "release", .45f }, { "clock", .18f }, { "speaker", .32f }, { "level", 0.125f } }),
            preset ("Toy: Plastic Organ Choir", { { "toyvoice", 4 }, { "osc1", 1 }, { "osc2", 2 }, { "tune", 10 },
                    { "oscmix", .38f }, { "cutoff", 4800 }, { "sag", .16f }, { "jitter", .08f },
                    { "attack", .08f }, { "sustain", .85f }, { "release", .65f }, { "speaker", .58f }, { "width", .82f }, { "level", 0.120f } }),
            route (preset ("Toy: Speak & Bend", { { "toyvoice", 5 }, { "osc1", 0 }, { "osc2", 1 }, { "tune", 3 },
                    { "oscmix", .30f }, { "cutoff", 8400 }, { "resonance", .32f }, { "clock", .30f },
                    { "pinbend", .22f }, { "speaker", .50f }, { "lforate", 1.8f }, { "level", 0.148f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::oscillatorMix, .65f),
            preset ("Bend: XOR Pin Cross", { { "toyvoice", 3 }, { "osc1", 2 }, { "osc2", 1 }, { "tune", 15 },
                    { "oscmix", .64f }, { "cutoff", 6200 }, { "pinbend", .62f }, { "clock", .26f },
                    { "fold", .24f }, { "width", .75f }, { "level", 0.118f } }),
            preset ("Bend: Clock Starve Chime", { { "toyvoice", 2 }, { "osc1", 3 }, { "osc2", 2 }, { "tune", 12 },
                    { "oscmix", .75f }, { "cutoff", 11000 }, { "clock", .58f }, { "decay", .70f },
                    { "sustain", .20f }, { "release", 1.1f }, { "width", .85f }, { "level", 0.132f } }),
            route (preset ("Bend: Shoegaze Toy Pad", { { "toyvoice", 6 }, { "osc1", 0 }, { "osc2", 1 }, { "tune", 14 },
                    { "oscmix", .48f }, { "cutoff", 3600 }, { "attack", .65f }, { "sustain", .82f },
                    { "release", 2.1f }, { "clock", .24f }, { "pinbend", .16f }, { "speaker", .36f },
                    { "width", .95f }, { "lforate", .32f }, { "level", 0.128f } }),
                    1, (int) CircuitSource::lfo, (int) CircuitDestination::cutoff, .35f)
        };

        jassert (factoryPresets.size() == 42);
        jassert (validateFactoryPrograms().wasOk());
    }

    void CircuitProcessor::prepareToPlay (double sampleRate, int)
    {
        synth.setCurrentPlaybackSampleRate (sampleRate);
        for (auto& value : scope)
            value.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
        uiEnergy.store (0.0f, std::memory_order_relaxed);
        for (auto& value : uiSource)
            value.store (0.0f, std::memory_order_relaxed);
        uiVoiceSounding.store (false, std::memory_order_relaxed);
    }

    void CircuitProcessor::pullParams()
    {
        // Ids are plain C strings here: this runs on the audio thread every
        // block, and a juce::String id would allocate on each lookup.
        auto value = [this] (const char* id)
        {
            if (auto* raw = apvts.getRawParameterValue (id))
                return raw->load();
            return 0.0f;
        };

        params.osc1Wave = (dsp::Oscillator::Wave) (int) value ("osc1");
        params.osc2Wave = (dsp::Oscillator::Wave) (int) value ("osc2");
        params.tuneCents = value ("tune");
        params.oscillatorMix = value ("oscmix");
        params.cutoff = value ("cutoff");
        params.resonance = value ("resonance");
        params.envelopeAmount = value ("envamount");
        params.envelope = { value ("attack"), value ("decay"),
                            value ("sustain"), value ("release") };
        params.sag = value ("sag");
        params.jitter = value ("jitter");
        params.bits = value ("bits");
        params.contact = value ("contact");
        params.feedback = value ("feedback");
        params.fold = value ("fold");
        params.lfoRateHz = value ("lforate");
        params.stereoWidth = value ("width");
        params.level = value ("level");
        params.shortCircuit = value ("short") > 0.5f;
        params.toyVoice    = (int) value ("toyvoice");
        params.clockStarve = value ("clock");
        params.pinBend     = value ("pinbend");
        params.stutter     = value ("stutter");
        params.speaker     = value ("speaker");
        params.touchX      = value ("touchx");
        params.touchY      = value ("touchy");

        for (int index = 0; index < 8; ++index)
        {
            const int number = index + 1;
            params.macros[(size_t) index] = value (ParameterId ("macro", number));
            auto& route = params.routes[(size_t) index];
            route.source = (CircuitSource) (int) value (ParameterId ("route", number, "src"));
            route.destination = (CircuitDestination) (int) value (ParameterId ("route", number, "dst"));
            route.amount = value (ParameterId ("route", number, "amt"));
        }
    }

    void CircuitProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        pullParams();
        buffer.clear();
        sourceTap.voice = nullptr;
        synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());

        // What each modulation source reads, for the editor's route meters.
        const bool sounding = sourceTap.voice != nullptr;
        for (int source = (int) CircuitSource::macro1; source < CircuitSourceTap::numSources; ++source)
        {
            const float reading = source <= (int) CircuitSource::macro8
                ? params.macros[(size_t) (source - (int) CircuitSource::macro1)]
                : sounding ? sourceTap.values[(size_t) source] : 0.0f;
            uiSource[(size_t) source].store (reading, std::memory_order_relaxed);
        }
        uiVoiceSounding.store (sounding, std::memory_order_relaxed);

        int write = scopeWrite.load (std::memory_order_relaxed);
        float energy = 0.0f;
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
        {
            float visual = 0.0f;
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                auto value = buffer.getSample (channel, sample);
                if (! std::isfinite (value))
                    value = 0.0f;
                value = dsp::softLimit (value);
                buffer.setSample (channel, sample, value);
                visual += value;
            }
            visual /= (float) juce::jmax (1, buffer.getNumChannels());
            scope[(size_t) write].store (visual, std::memory_order_relaxed);
            write = (write + 1) % scopeSize;
            energy += visual * visual;
        }
        scopeWrite.store (write, std::memory_order_release);
        uiEnergy.store (std::sqrt (energy / (float) juce::jmax (1, buffer.getNumSamples())),
                        std::memory_order_relaxed);
    }

    void CircuitProcessor::setRealParameter (const juce::String& id, float realValue)
    {
        if (auto* parameter = apvts.getParameter (id))
        {
            const auto value = parameter->convertTo0to1 (realValue);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (value);
            parameter->endChangeGesture();
        }
    }

    void CircuitProcessor::randomizePatch (float intensity, bool routesOnly, std::uint32_t seed)
    {
        jassert (juce::MessageManager::getInstance()->isThisTheMessageThread());
        previousRandomState = apvts.copyState();
        intensity = juce::jlimit (0.0f, 1.0f, intensity);
        if (seed == 0)
            seed = (std::uint32_t) juce::Time::getMillisecondCounter()
                 ^ randomizeCounter.fetch_add (1, std::memory_order_relaxed) * 0x9e3779b9u;
        juce::Random random ((juce::int64) seed);

        auto blendTo = [this, intensity] (const juce::String& id, float target)
        {
            if (auto* parameter = apvts.getParameter (id))
            {
                const float current = parameter->convertFrom0to1 (parameter->getValue());
                setRealParameter (id, current + (target - current) * intensity);
            }
        };

        for (int route = 1; route <= 8; ++route)
        {
            const auto number = juce::String (route);
            if (routesOnly || random.nextFloat() < intensity)
            {
                setRealParameter ("route" + number + "src", (float) (1 + random.nextInt (14)));
                setRealParameter ("route" + number + "dst", (float) (1 + random.nextInt (10)));
            }
            float amount = random.nextFloat() * 2.0f - 1.0f;
            if (std::abs (amount) < 0.18f)
                amount = std::copysign (0.18f, amount == 0.0f ? 1.0f : amount);
            blendTo ("route" + number + "amt", amount);
        }

        if (! routesOnly)
        {
            for (int macro = 1; macro <= 8; ++macro)
                blendTo ("macro" + juce::String (macro), random.nextFloat());
            blendTo ("sag", random.nextFloat() * 0.62f);
            blendTo ("jitter", random.nextFloat() * 0.54f);
            blendTo ("bits", random.nextFloat() * 0.72f);
            blendTo ("contact", random.nextFloat() * 0.42f);
            blendTo ("feedback", random.nextFloat() * 0.62f);
            blendTo ("fold", random.nextFloat() * 0.76f);
            blendTo ("clock", random.nextFloat() * 0.55f);
            blendTo ("pinbend", random.nextFloat() * 0.50f);
            blendTo ("stutter", random.nextFloat() * 0.35f);
            blendTo ("speaker", random.nextFloat() * 0.65f);
            blendTo ("oscmix", random.nextFloat());
            blendTo ("resonance", random.nextFloat() * 0.72f);
            blendTo ("cutoff", 80.0f * std::pow (200.0f, random.nextFloat()));
            blendTo ("lforate", 0.05f * std::pow (220.0f, random.nextFloat()));
            blendTo ("width", random.nextFloat());
            blendTo ("attack", random.nextFloat() * random.nextFloat() * 1.2f);
            blendTo ("release", 0.05f + random.nextFloat() * 2.2f);
        }
    }

    bool CircuitProcessor::restoreBeforeRandomize()
    {
        jassert (juce::MessageManager::getInstance()->isThisTheMessageThread());
        if (! previousRandomState.isValid())
            return false;
        apvts.replaceState (previousRandomState.createCopy());
        previousRandomState = {};
        return true;
    }

    juce::String CircuitProcessor::routeSummary (int slot) const
    {
        if (! juce::isPositiveAndBelow (slot, 8))
            return {};
        const auto number = juce::String (slot + 1);
        const int source = (int) apvts.getRawParameterValue ("route" + number + "src")->load();
        const int destination = (int) apvts.getRawParameterValue ("route" + number + "dst")->load();
        const float amount = apvts.getRawParameterValue ("route" + number + "amt")->load();
        return sourceNames()[juce::jlimit (0, sourceNames().size() - 1, source)]
             + " -> " + destinationNames()[juce::jlimit (0, destinationNames().size() - 1, destination)]
             + " " + juce::String (amount >= 0.0f ? "+" : "") + juce::String (amount, 2);
    }

    juce::AudioProcessorEditor* CircuitProcessor::createEditor()
    {
        return new CircuitEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::CircuitProcessor();
}
#endif
