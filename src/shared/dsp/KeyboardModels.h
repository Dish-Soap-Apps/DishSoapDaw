#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace dishsoap::dsp
{
    namespace keys
    {
        constexpr float pi = 3.14159265358979323846f;
        constexpr float twoPi = 2.0f * pi;

        inline float midiNoteHz (int note) noexcept
        {
            return 440.0f * std::pow (2.0f, ((float) note - 69.0f) / 12.0f);
        }

        struct OperatorEnvelope
        {
            float attack = 0.002f;
            float decay = 0.5f;
            float sustain = 0.0f;
            float release = 0.2f;
        };

        struct FmPatch
        {
            std::array<float, 6> ratio { 1.0f, 2.0f, 1.0f, 3.0f, 2.0f, 5.0f };
            std::array<float, 6> fixedHz {};
            std::array<float, 6> level { 0.75f, 0.0f, 0.35f, 0.0f, 0.12f, 0.0f };
            std::array<float, 6> index { 0.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0.5f };
            std::array<float, 6> velocitySensitivity { 0.45f, 0.8f, 0.35f, 0.7f, 0.2f, 0.5f };
            std::array<float, 6> keyScale { 0.0f, 0.15f, 0.0f, 0.1f, 0.0f, 0.0f };
            std::array<OperatorEnvelope, 6> envelope {};
            int algorithm = 0; // 0 paired, 1 two 3-op stacks, 2 long+pair, 3 additive
            float feedback = 0.0f;
            float outputGain = 0.45f;
        };

        inline FmPatch electricPianoPatch() noexcept
        {
            FmPatch p;
            p.algorithm = 0;
            p.ratio = { 1.0f, 14.0f, 1.0f, 1.01f, 2.0f, 3.0f };
            p.level = { 0.78f, 0.0f, 0.34f, 0.0f, 0.13f, 0.0f };
            p.index = { 0.0f, 2.7f, 0.0f, 0.75f, 0.0f, 0.32f };
            p.velocitySensitivity = { 0.45f, 1.0f, 0.32f, 0.7f, 0.25f, 0.6f };
            p.keyScale = { 0.0f, 0.24f, 0.0f, 0.1f, 0.0f, 0.05f };
            p.envelope = {
                OperatorEnvelope { 0.002f, 2.4f, 0.17f, 0.45f },
                OperatorEnvelope { 0.001f, 0.42f, 0.0f, 0.08f },
                OperatorEnvelope { 0.004f, 1.5f, 0.12f, 0.38f },
                OperatorEnvelope { 0.001f, 0.75f, 0.0f, 0.12f },
                OperatorEnvelope { 0.003f, 0.8f, 0.0f, 0.25f },
                OperatorEnvelope { 0.001f, 0.32f, 0.0f, 0.08f }
            };
            p.feedback = 0.04f;
            p.outputGain = 0.56f;
            return p;
        }

        inline FmPatch bellPatch() noexcept
        {
            FmPatch p;
            p.algorithm = 2;
            p.ratio = { 1.0f, 2.71f, 5.43f, 1.0f, 4.17f, 7.11f };
            p.level = { 0.72f, 0.0f, 0.0f, 0.24f, 0.0f, 0.0f };
            p.index = { 0.0f, 2.8f, 2.2f, 0.0f, 1.7f, 1.1f };
            p.velocitySensitivity = { 0.25f, 0.85f, 0.75f, 0.2f, 0.7f, 0.6f };
            p.keyScale = { 0.0f, 0.15f, 0.22f, 0.0f, 0.12f, 0.18f };
            p.envelope = {
                OperatorEnvelope { 0.001f, 3.8f, 0.0f, 1.2f },
                OperatorEnvelope { 0.001f, 1.9f, 0.0f, 0.45f },
                OperatorEnvelope { 0.001f, 0.72f, 0.0f, 0.2f },
                OperatorEnvelope { 0.001f, 2.8f, 0.0f, 0.9f },
                OperatorEnvelope { 0.001f, 1.1f, 0.0f, 0.3f },
                OperatorEnvelope { 0.001f, 0.5f, 0.0f, 0.15f }
            };
            p.feedback = 0.08f;
            p.outputGain = 0.42f;
            return p;
        }

        inline FmPatch malletPatch() noexcept
        {
            auto p = electricPianoPatch();
            p.ratio = { 1.0f, 3.0f, 2.0f, 7.0f, 0.5f, 5.0f };
            p.level = { 0.72f, 0.0f, 0.24f, 0.0f, 0.16f, 0.0f };
            p.index = { 0.0f, 1.9f, 0.0f, 0.8f, 0.0f, 0.35f };
            for (size_t i = 0; i < p.envelope.size(); ++i)
                p.envelope[i] = OperatorEnvelope { 0.001f,
                    i % 2 == 0 ? 0.72f : 0.19f, 0.0f, 0.12f };
            p.outputGain = 0.5f;
            return p;
        }

        inline FmPatch bassPatch() noexcept
        {
            FmPatch p;
            p.algorithm = 1;
            p.ratio = { 1.0f, 1.0f, 2.0f, 0.5f, 1.0f, 3.0f };
            p.level = { 0.78f, 0.0f, 0.0f, 0.36f, 0.0f, 0.0f };
            p.index = { 0.0f, 2.5f, 0.72f, 0.0f, 1.25f, 0.38f };
            p.velocitySensitivity = { 0.2f, 0.75f, 0.5f, 0.15f, 0.6f, 0.4f };
            p.envelope = {
                OperatorEnvelope { 0.002f, 0.65f, 0.55f, 0.18f },
                OperatorEnvelope { 0.001f, 0.24f, 0.08f, 0.08f },
                OperatorEnvelope { 0.001f, 0.12f, 0.0f, 0.05f },
                OperatorEnvelope { 0.002f, 0.9f, 0.6f, 0.2f },
                OperatorEnvelope { 0.001f, 0.32f, 0.05f, 0.1f },
                OperatorEnvelope { 0.001f, 0.15f, 0.0f, 0.05f }
            };
            p.feedback = 0.15f;
            p.outputGain = 0.5f;
            return p;
        }

        class FmVoice
        {
        public:
            void prepare (double newSampleRate) noexcept
            {
                sampleRate = std::max (8000.0, newSampleRate);
                reset();
            }

            void reset() noexcept
            {
                active = false;
                phases.fill (0.0f);
                envLevels.fill (0.0f);
                envStages.fill (0);
                feedbackSample = 0.0f;
            }

            void noteOn (int midiNote, float newVelocity, const FmPatch& newPatch) noexcept
            {
                patch = newPatch;
                note = midiNote;
                velocity = std::clamp (newVelocity, 0.0f, 1.0f);
                baseFrequency = midiNoteHz (note);
                phases.fill (0.0f);
                envLevels.fill (0.0f);
                envStages.fill (1);
                feedbackSample = 0.0f;
                active = true;
            }

            void noteOff() noexcept
            {
                for (auto& stage : envStages)
                    if (stage != 0) stage = 3;
            }

            bool isActive() const noexcept { return active; }
            int currentNote() const noexcept { return note; }
            void setPitchBend (float semitones) noexcept { pitchBend = semitones; }
            void setPressure (float value) noexcept { pressure = std::clamp (value, 0.0f, 1.0f); }
            void setTimbre (float value) noexcept { timbre = std::clamp (value, 0.0f, 1.0f); }

            float next() noexcept
            {
                if (! active) return 0.0f;

                std::array<float, 6> env {};
                bool anyEnvelope = false;
                for (size_t i = 0; i < env.size(); ++i)
                {
                    env[i] = advanceEnvelope (i);
                    anyEnvelope = anyEnvelope || envStages[i] != 0;
                    const float frequency = patch.fixedHz[i] > 0.0f ? patch.fixedHz[i]
                        : baseFrequency * patch.ratio[i] * std::pow (2.0f, pitchBend / 12.0f);
                    phases[i] += twoPi * frequency / (float) sampleRate;
                    if (phases[i] >= twoPi) phases[i] -= twoPi;
                }
                if (! anyEnvelope)
                {
                    active = false;
                    return 0.0f;
                }

                const auto op = [&] (size_t i, float phaseMod) noexcept
                {
                    const float velocityGain = 1.0f - patch.velocitySensitivity[i]
                                             + patch.velocitySensitivity[i] * velocity;
                    const float scale = std::pow (2.0f,
                        -patch.keyScale[i] * ((float) note - 60.0f) / 12.0f);
                    return std::sin (phases[i] + phaseMod) * env[i] * velocityGain * scale;
                };
                const float feedback = feedbackSample * patch.feedback * (2.0f + timbre * 2.0f);
                const float o5 = op (5, feedback);
                feedbackSample = o5;

                float output = 0.0f;
                switch (std::clamp (patch.algorithm, 0, 3))
                {
                    case 0: // three independent carrier/modulator pairs
                        output = op (0, op (1, 0.0f) * patch.index[1] * (1.0f + timbre)) * patch.level[0]
                               + op (2, op (3, 0.0f) * patch.index[3]) * patch.level[2]
                               + op (4, o5 * patch.index[5]) * patch.level[4];
                        break;
                    case 1: // two three-operator stacks
                        output = op (0, op (1, op (2, 0.0f) * patch.index[2]) * patch.index[1]) * patch.level[0]
                               + op (3, op (4, o5 * patch.index[5]) * patch.index[4]) * patch.level[3];
                        break;
                    case 2: // metallic four-op stack plus a two-op body
                        output = op (0, op (1, op (2, o5 * patch.index[5]) * patch.index[2])
                                         * patch.index[1]) * patch.level[0]
                               + op (3, op (4, 0.0f) * patch.index[4]) * patch.level[3];
                        break;
                    case 3: // additive/organ-like six carriers
                        for (size_t i = 0; i < 6; ++i)
                            output += op (i, i == 5 ? feedback : 0.0f) * patch.level[i];
                        break;
                }
                return std::tanh (output * patch.outputGain
                                  * (0.88f + pressure * 0.22f));
            }

        private:
            float advanceEnvelope (size_t i) noexcept
            {
                auto& value = envLevels[i];
                auto& stage = envStages[i];
                const auto& e = patch.envelope[i];
                const auto coefficient = [&] (float seconds)
                {
                    return 1.0f - std::exp (-1.0f /
                        (std::max (0.00005f, seconds) * (float) sampleRate));
                };
                if (stage == 1)
                {
                    value += (1.0f - value) * coefficient (e.attack);
                    if (value > 0.999f) { value = 1.0f; stage = 2; }
                }
                else if (stage == 2)
                    value += (std::clamp (e.sustain, 0.0f, 1.0f) - value) * coefficient (e.decay);
                else if (stage == 3)
                {
                    value += (0.0f - value) * coefficient (e.release);
                    if (value < 0.00005f) { value = 0.0f; stage = 0; }
                }
                return value;
            }

            FmPatch patch {};
            std::array<float, 6> phases {};
            std::array<float, 6> envLevels {};
            std::array<int, 6> envStages {};
            double sampleRate = 48000.0;
            float baseFrequency = 440.0f;
            float velocity = 1.0f, pitchBend = 0.0f, pressure = 0.0f, timbre = 0.0f;
            float feedbackSample = 0.0f;
            int note = -1;
            bool active = false;
        };

        struct TonewheelPatch
        {
            // 16', 5 1/3', 8', 4', 2 2/3', 2', 1 3/5', 1 1/3', 1'
            std::array<float, 9> drawbars { 0.8f, 0.0f, 0.8f, 0.6f, 0.0f,
                                            0.35f, 0.0f, 0.0f, 0.15f };
            float keyClick = 0.22f;
            float leakage = 0.015f;
            float percussion = 0.25f;
            bool percussionThird = true;
            float chorusVibrato = 0.22f;
            float outputGain = 0.23f;
        };

        class TonewheelVoice
        {
        public:
            void prepare (double newSampleRate) noexcept
            {
                sampleRate = std::max (8000.0, newSampleRate);
                reset();
            }

            void reset() noexcept
            {
                phases.fill (0.0f);
                envelope = clickEnvelope = percussionEnvelope = 0.0f;
                active = false;
            }

            void noteOn (int midiNote, float newVelocity, const TonewheelPatch& newPatch) noexcept
            {
                note = midiNote;
                velocity = std::clamp (newVelocity, 0.0f, 1.0f);
                patch = newPatch;
                frequency = midiNoteHz (note);
                envelope = 0.0f;
                clickEnvelope = 1.0f;
                percussionEnvelope = 1.0f;
                noiseState = 0x9e3779b9u ^ ((std::uint32_t) midiNote * 0x85ebca6bu);
                for (size_t i = 0; i < phases.size(); ++i)
                    phases[i] = std::fmod ((float) (midiNote * (int) (i + 3)) * 0.173f, twoPi);
                active = true;
                releasing = false;
            }

            void noteOff() noexcept { releasing = true; }
            bool isActive() const noexcept { return active; }
            int currentNote() const noexcept { return note; }
            void setPitchBend (float semitones) noexcept { pitchBend = semitones; }
            void setPressure (float value) noexcept { pressure = std::clamp (value, 0.0f, 1.0f); }
            void setTimbre (float value) noexcept { timbre = std::clamp (value, 0.0f, 1.0f); }

            float next (float chorusPhase) noexcept
            {
                if (! active) return 0.0f;
                const float attackCoeff = 1.0f - std::exp (-1.0f / (0.004f * (float) sampleRate));
                const float releaseCoeff = 1.0f - std::exp (-1.0f / (0.055f * (float) sampleRate));
                envelope += ((releasing ? 0.0f : 1.0f) - envelope)
                          * (releasing ? releaseCoeff : attackCoeff);
                if (releasing && envelope < 0.00005f)
                {
                    active = false;
                    return 0.0f;
                }

                static constexpr std::array<float, 9> ratios {
                    0.5f, 1.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f
                };
                const float vibrato = patch.chorusVibrato * 0.0022f * std::sin (chorusPhase);
                float wheels = 0.0f, gainSum = 0.0f;
                for (size_t i = 0; i < phases.size(); ++i)
                {
                    const float drawbar = std::clamp (patch.drawbars[i], 0.0f, 1.0f);
                    const float brightScale = 1.0f + timbre * 0.75f * (float) i / 8.0f;
                    const float gain = drawbar * drawbar * brightScale;
                    phases[i] += twoPi * frequency * std::pow (2.0f, pitchBend / 12.0f)
                               * ratios[i] * (1.0f + vibrato)
                               / (float) sampleRate;
                    if (phases[i] >= twoPi) phases[i] -= twoPi;
                    wheels += std::sin (phases[i]) * gain;
                    gainSum += gain;
                }
                wheels /= std::max (0.7f, std::sqrt (gainSum));

                noiseState ^= noiseState << 13;
                noiseState ^= noiseState >> 17;
                noiseState ^= noiseState << 5;
                const float noise = (float) (noiseState & 0xffffu) / 32767.5f - 1.0f;
                clickEnvelope *= std::exp (-1.0f / (0.009f * (float) sampleRate));
                percussionEnvelope *= std::exp (-1.0f / (0.42f * (float) sampleRate));
                const float percussionRatio = patch.percussionThird ? 3.0f : 2.0f;
                const float percussion = std::sin (phases[2] * percussionRatio)
                                       * percussionEnvelope * patch.percussion;
                const float leakage = std::sin (phases[2] * 0.997f + 0.37f)
                                    * patch.leakage;
                const float value = wheels + percussion + noise * clickEnvelope * patch.keyClick
                                  + leakage;
                return std::tanh (value * envelope * patch.outputGain
                                  * (0.35f + 0.65f * velocity) * (0.9f + pressure * 0.2f));
            }

        private:
            TonewheelPatch patch {};
            std::array<float, 9> phases {};
            double sampleRate = 48000.0;
            float frequency = 440.0f, velocity = 1.0f;
            float pitchBend = 0.0f, pressure = 0.0f, timbre = 0.0f;
            float envelope = 0.0f, clickEnvelope = 0.0f, percussionEnvelope = 0.0f;
            std::uint32_t noiseState = 1u;
            int note = -1;
            bool active = false, releasing = false;
        };

        class RotarySpeaker
        {
        public:
            void prepare (double newSampleRate) noexcept
            {
                sampleRate = std::max (8000.0, newSampleRate);
                crossoverCoeff = 1.0f - std::exp (-twoPi * 760.0f / (float) sampleRate);
                reset();
            }

            void reset() noexcept
            {
                lowState = hornPhase = drumPhase = 0.0f;
                hornHz = 0.8f;
                drumHz = 0.65f;
            }

            void setFast (bool shouldBeFast) noexcept { mode = shouldBeFast ? 2 : 1; }
            void setMode (int newMode) noexcept { mode = std::clamp (newMode, 0, 2); }

            std::array<float, 2> process (float input) noexcept
            {
                const bool fast = mode == 2;
                const float hornTarget = mode == 0 ? 0.0f : fast ? 6.6f : 0.82f;
                const float drumTarget = mode == 0 ? 0.0f : fast ? 5.7f : 0.68f;
                const float hornRamp = 1.0f - std::exp (-1.0f /
                    ((fast ? 0.72f : 1.8f) * (float) sampleRate));
                const float drumRamp = 1.0f - std::exp (-1.0f /
                    ((fast ? 1.35f : 2.4f) * (float) sampleRate));
                hornHz += (hornTarget - hornHz) * hornRamp;
                drumHz += (drumTarget - drumHz) * drumRamp;
                hornPhase += twoPi * hornHz / (float) sampleRate;
                drumPhase += twoPi * drumHz / (float) sampleRate;
                if (hornPhase >= twoPi) hornPhase -= twoPi;
                if (drumPhase >= twoPi) drumPhase -= twoPi;

                lowState += (input - lowState) * crossoverCoeff;
                const float low = lowState;
                const float high = input - low;
                const float horn = std::sin (hornPhase);
                const float drum = std::sin (drumPhase + 0.7f);
                const float left = low * (0.78f + 0.20f * drum)
                                 + high * (0.70f + 0.30f * horn);
                const float right = low * (0.78f - 0.20f * drum)
                                  + high * (0.70f - 0.30f * horn);
                return { std::tanh (left), std::tanh (right) };
            }

            float currentHornHz() const noexcept { return hornHz; }
            float currentDrumHz() const noexcept { return drumHz; }

        private:
            double sampleRate = 48000.0;
            float crossoverCoeff = 0.1f, lowState = 0.0f;
            float hornPhase = 0.0f, drumPhase = 0.0f;
            float hornHz = 0.8f, drumHz = 0.65f;
            int mode = 1;
        };
    }
}
