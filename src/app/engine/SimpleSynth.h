#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>
#include <vector>

namespace dishsoap
{
    // The Phase 6 built-in instrument: an 8-voice polyphonic synth, one per
    // MIDI track slot. Deliberately simple — a slightly-softened sawtooth
    // through a juce::ADSR envelope — because its job is to make MIDI audible
    // until real instruments arrive in Phase 8.
    //
    // It responds to MIDI controllers so clip/live CC lanes are audible without
    // a hosted plugin: pitch-bend (voice frequency), mod-wheel CC1 (vibrato),
    // sustain CC64 (hold released notes), and expression CC11 / volume CC7
    // (output gain). It has no filter, so filter CC (74) is a no-op here.
    //
    // Everything is pre-allocated and bounded: audio-thread safe by
    // construction. Notes carry their length, so each voice counts down and
    // releases itself — no separate note-off bookkeeping for clip playback.
    class SimpleSynth
    {
    public:
        void prepare (double newSampleRate, int maxBlock = 8192)
        {
            sampleRate = newSampleRate;
            for (auto& v : voices)
            {
                v.adsr.setSampleRate (sampleRate);
                v.adsr.setParameters ({ 0.005f, 0.06f, 0.8f, 0.12f });
                v.active = false;
                v.sustained = false;
            }
            // Controller smoothers (short ramps hide the block-granular updates).
            modDepth  .reset (sampleRate, 0.03);  modDepth  .setCurrentAndTargetValue (0.0f);
            gainMult  .reset (sampleRate, 0.02);  gainMult  .setCurrentAndTargetValue (1.0f);
            lfoPhase = 0.0; sustainOn = false; expression = 1.0f; volume = 1.0f;
            channelBend.fill (1.0f);
            channelPressure.fill (0.0f);
            channelTimbre.fill (0.5f);
            vibBuf .assign ((size_t) maxBlock, 1.0f);
            gainBuf.assign ((size_t) maxBlock, 1.0f);
        }

        // sustainSamples < 0 = hold until noteOff() (live playing).
        // delaySamples lets clip playback start a note mid-block, sample-accurately.
        void noteOn (int note, float velocity, juce::int64 sustainSamples,
                     int delaySamples = 0, int channel = 1) noexcept
        {
            const int ch = juce::jlimit (1, 16, channel);
            auto& v = findVoice (note, ch);
            v.note = note;
            v.channel = ch;
            v.phase = 0.0;
            v.increment = juce::MidiMessage::getMidiNoteInHertz (note) / sampleRate;
            v.gain = 0.25f * juce::jlimit (0.0f, 1.0f, velocity);
            v.samplesLeft = sustainSamples;
            v.startDelay = delaySamples;
            v.active = true;
            v.sustained = false;
            v.adsr.reset();
            v.adsr.noteOn();
        }

        void noteOff (int note, int channel = 0) noexcept
        {
            for (auto& v : voices)
                if (v.active && v.note == note && v.samplesLeft < 0
                    && (channel == 0 || v.channel == channel))
                {
                    if (sustainOn) v.sustained = true;   // pedal down: defer release
                    else           v.adsr.noteOff();
                }
        }

        void allNotesOff() noexcept
        {
            sustainOn = false;
            for (auto& v : voices) { v.adsr.noteOff(); v.sustained = false; }
        }

        // Silence at once and forget every voice, the pedal and controller
        // state: the clean start of an offline render, not a musical release.
        // No allocation, unlike prepare().
        void reset() noexcept
        {
            for (auto& v : voices)
            {
                v.adsr.reset();
                v.active = false;
                v.sustained = false;
                v.samplesLeft = -1;
                v.startDelay = 0;
                v.lastEnv = 0.0f;
            }
            modDepth.setCurrentAndTargetValue (0.0f);
            gainMult.setCurrentAndTargetValue (1.0f);
            lfoPhase = 0.0; sustainOn = false; expression = 1.0f; volume = 1.0f;
            channelBend.fill (1.0f);
            channelPressure.fill (0.0f);
            channelTimbre.fill (0.5f);
        }

        // MIDI controller ingestion (called per block from the engine). Updates
        // targets; render() smooths them per sample.
        void handleController (const juce::MidiMessage& m) noexcept
        {
            const size_t channel = (size_t) juce::jlimit (0, 15, m.getChannel() - 1);
            if (m.isPitchWheel())
            {
                const float semis = (float) (m.getPitchWheelValue() - 8192)
                                  / 8192.0f * bendRangeSemis;
                channelBend[channel] = std::pow (2.0f, semis / 12.0f);
            }
            else if (m.isChannelPressure())
            {
                channelPressure[channel] = (float) m.getChannelPressureValue() / 127.0f;
            }
            else if (m.isController())
            {
                const int cc = m.getControllerNumber();
                const float v = (float) m.getControllerValue() / 127.0f;
                if      (cc == 1)  modDepth.setTargetValue (v);                 // mod wheel -> vibrato
                else if (cc == 11) { expression = v; gainMult.setTargetValue (expression * volume); }
                else if (cc == 7)  { volume     = v; gainMult.setTargetValue (expression * volume); }
                else if (cc == 64) setSustain (m.getControllerValue() >= 64);   // sustain pedal
                else if (cc == 74) channelTimbre[channel] = v;
            }
        }

        void setBendRange (int semitones) noexcept
        {
            bendRangeSemis = (float) juce::jlimit (1, 96, semitones);
        }

        void setSustain (bool on) noexcept
        {
            if (sustainOn && ! on)          // pedal up: release everything it held
                for (auto& v : voices)
                    if (v.sustained) { v.adsr.noteOff(); v.sustained = false; }
            sustainOn = on;
        }

        // ADD into the buffer (the track buffer may already hold routed audio).
        void render (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
        {
            // Precompute the per-sample control signals once (they're synth-global,
            // not per-voice), then render every voice against them.
            const int n = juce::jmin (numSamples, (int) vibBuf.size());
            const double lfoInc = vibratoHz / sampleRate;
            for (int i = 0; i < n; ++i)
            {
                const float md = modDepth.getNextValue();
                lfoPhase += lfoInc; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
                vibBuf[(size_t) i] = 1.0f + md * vibratoAmt
                                            * (float) std::sin (lfoPhase * juce::MathConstants<double>::twoPi);
                gainBuf[(size_t) i] = gainMult.getNextValue();
            }

            for (auto& v : voices)
            {
                if (! v.active)
                    continue;

                for (int i = 0; i < numSamples; ++i)
                {
                    if (v.startDelay > 0)   // waiting for its in-block start
                    {
                        --v.startDelay;
                        continue;
                    }

                    if (v.samplesLeft == 0)
                    {
                        if (sustainOn) { v.sustained = true; v.samplesLeft = -3; }  // held by pedal
                        else           { v.adsr.noteOff();   v.samplesLeft = -2; }  // release
                    }
                    else if (v.samplesLeft > 0)
                    {
                        --v.samplesLeft;
                    }

                    const float env = v.adsr.getNextSample();
                    v.lastEnv = env;
                    if (env <= 0.0001f && ! v.adsr.isActive())
                    {
                        v.active = false;
                        break;
                    }

                    const int ci = juce::jmin (i, n - 1);
                    // Softened saw: a raw ramp minus a little of its cube
                    // knocks the harshest harmonics down. Cheap and bounded.
                    const float raw = (float) (2.0 * v.phase - 1.0);
                    const size_t channel = (size_t) juce::jlimit (0, 15, v.channel - 1);
                    const float soften = 0.48f - 0.26f * channelTimbre[channel];
                    const float pressureGain = 1.0f + 0.25f * channelPressure[channel];
                    const float sample = (raw - soften * raw * raw * raw)
                                         * v.gain * env * gainBuf[(size_t) ci] * pressureGain;

                    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                        buffer.addSample (ch, i, sample);

                    v.phase += v.increment * channelBend[channel] * vibBuf[(size_t) ci];
                    if (v.phase >= 1.0)
                        v.phase -= 1.0;
                    else if (v.phase < 0.0)
                        v.phase += 1.0;
                }
            }
        }

    private:
        struct Voice
        {
            juce::ADSR adsr;
            double phase = 0.0, increment = 0.0;
            float gain = 0.0f, lastEnv = 0.0f;
            int note = -1, channel = 1, startDelay = 0;
            juce::int64 samplesLeft = -1;
            bool active = false;
            bool sustained = false;   // held by the sustain pedal past its release
        };

        Voice& findVoice (int note, int channel) noexcept
        {
            // Re-trigger the same note, else take a free voice, else steal
            // the quietest (lowest envelope level at last render).
            for (auto& v : voices)
                if (v.active && v.note == note && v.channel == channel) return v;
            for (auto& v : voices) if (! v.active)                 return v;

            auto* steal = &voices[0];
            for (auto& v : voices)
                if (v.lastEnv < steal->lastEnv)
                    steal = &v;
            return *steal;
        }

        float bendRangeSemis = 2.0f;
        static constexpr float vibratoHz      = 5.5f;
        static constexpr float vibratoAmt     = 0.02f;  // full mod = ~+/-34 cents

        std::array<Voice, 16> voices;
        std::array<float, 16> channelBend {};
        std::array<float, 16> channelPressure {};
        std::array<float, 16> channelTimbre {};
        double sampleRate = 44100.0;

        juce::SmoothedValue<float> modDepth { 0.0f }, gainMult { 1.0f };
        double lfoPhase = 0.0;
        bool   sustainOn = false;
        float  expression = 1.0f, volume = 1.0f;
        std::vector<float> vibBuf, gainBuf;   // per-block control signals
    };
}
