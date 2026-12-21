#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <vector>

namespace dishsoap::dsp
{
    enum class GuitarArticulation
    {
        sustain = 0,
        palmMute,
        deadNote,
        harmonic
    };

    enum class GuitarLegatoGesture
    {
        hammerOn = 0,
        pullOff,
        slide
    };

    struct GuitarExcitation
    {
        GuitarArticulation articulation = GuitarArticulation::sustain;
        float velocity = 0.8f;
        float pickPosition = 0.22f;
        float brightness = 0.72f;
        float decaySeconds = 3.5f;
        float pickupPosition = 0.14f;
        float pickupAmount = 0.0f;
        float stiffness = 0.0f;
        float palmPressure = 0.82f;
        float palmPosition = 0.05f;
        float pickHardness = 0.68f;
        float pickDirection = 1.0f;
        float stringGauge = 0.5f;
        float pluckBloom = 0.0f;  // 0..1: velocity- & gauge-scaled string-tension pitch sharpness on attack
        float fretNoise = 0.0f;   // 0..1: subtle fret buzz on heavy low hits + wound-string slide squeak
        float shimmer = 0.0f;     // 0..1: coupled two-plane string beating & organic sustain
        std::uint32_t seed = 1;
    };

    // A bounded extended Karplus-Strong string used to answer the feasibility
    // question before a plugin/UI contract is committed. prepare() owns the only
    // allocation; trigger(), pitch changes and render() are realtime-safe.
    class ModeledGuitarString
    {
    public:
        void prepare (double newSampleRate, float minimumFrequency = 38.0f)
        {
            sampleRate = std::max (8000.0, newSampleRate);
            dcCoefficient = std::exp (-6.28318530718f * 12.0f / (float) sampleRate);
            pickupSlew = 1.0f - std::exp (-1.0f / ((float) sampleRate * 0.005f));
            handoverLength = std::max (1, (int) std::lround (sampleRate * 0.00075));
            const auto required = (int) std::ceil (sampleRate / std::max (10.0f, minimumFrequency)) + 16;
            buffer.assign ((size_t) required, 0.0f);
            reset();
        }

        void reset() noexcept
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            writeIndex = 0;
            currentDelay = currentPeriod = targetPeriod = 100.0f;
            tuningOffset = targetTuningOffset = 0.0f;
            tuningCountdown = 0;
            previousDelayed = loopState = dcInput = dcOutput = 0.0f;
            dispersionInput = dispersionOutput = externalExcitation = 0.0f;
            palmFilterState = transientNoiseState = 0.0f;
            pickTransientEnvelope = bridgeTransientEnvelope = bridgePhase = 0.0f;
            energy = 0.0f;
            samplesAlive = 0;
            lastOutput = handoverCorrection = 0.0f;
            handoverRemaining = releaseRemaining = 0;
            needsHandover = false;
            releaseGain = releaseMultiplier = 1.0f;
            active = palmMuted = false;
            // Unplayed strings may be excited by sympathetic coupling. Reset their timbre too,
            // otherwise a new prepare/panic inherits whichever articulation last used them.
            rngState = 1;
            glideCoefficient = feedbackScale = 1.0f;
            palmAmount = targetPalmAmount = 0.0f;
            palmPole = 0.475f;
            palmContactPosition = targetPalmPosition = 0.05f;
            pickHardness = 0.68f;
            pickPolarity = 1.0f;
            stringGauge = 0.5f;
            pluckBloom = fretNoise = shimmer = 0.0f;
            tensionCents = 0.0f; tensionDecay = 0.999f;
            buzzEnvelope = 0.0f; buzzDecay = 0.999f; buzzFilterState = 0.0f;
            slideNoiseEnvelope = 0.0f; slideNoiseDecay = 0.999f;
            slideBpLow = slideBpBand = 0.0f; slideBpF = 0.35f;
            shimmerPhase = shimmerPhaseDelta = 0.0f;
            pickTransientDecay = bridgeTransientDecay = bridgePhaseDelta = 0.0f;
            baseBrightness = targetBrightness = brightness = 0.7f;
            decaySeconds = 3.5f;
            outputGain = 0.5f;
            pickupPosition = targetPickupPosition = 0.14f;
            pickupAmount = targetPickupAmount = stiffness = 0.0f;
            currentArticulation = GuitarArticulation::sustain;
        }

        void trigger (float frequency, GuitarExcitation excitation) noexcept
        {
            if (buffer.empty())
                return;

            excitation.velocity = std::clamp (excitation.velocity, 0.0f, 1.0f);
            excitation.pickPosition = std::clamp (excitation.pickPosition, 0.05f, 0.95f);
            excitation.brightness = std::clamp (excitation.brightness, 0.0f, 1.0f);
            excitation.pickupPosition = std::clamp (excitation.pickupPosition, 0.03f, 0.48f);
            excitation.pickupAmount = std::clamp (excitation.pickupAmount, 0.0f, 1.0f);
            excitation.stiffness = std::clamp (excitation.stiffness, 0.0f, 1.0f);
            excitation.palmPressure = std::clamp (excitation.palmPressure, 0.0f, 1.0f);
            excitation.palmPosition = std::clamp (excitation.palmPosition, 0.025f, 0.24f);
            excitation.pickHardness = std::clamp (excitation.pickHardness, 0.0f, 1.0f);
            excitation.pickDirection = std::clamp (excitation.pickDirection, -1.0f, 1.0f);
            excitation.stringGauge = std::clamp (excitation.stringGauge, 0.0f, 1.0f);

            float effectiveFrequency = frequency;
            if (excitation.articulation == GuitarArticulation::harmonic)
                effectiveFrequency *= 2.0f;

            const bool preserveMutedEnergy = active && palmMuted
                && excitation.articulation == GuitarArticulation::palmMute;
            needsHandover = active;
            handoverRemaining = 0;
            releaseGain = releaseMultiplier = 1.0f;
            releaseRemaining = 0;
            if (! preserveMutedEnergy)
            {
                std::fill (buffer.begin(), buffer.end(), 0.0f);
                writeIndex = 0;
            }
            previousDelayed = loopState = dcInput = dcOutput = 0.0f;
            dispersionInput = dispersionOutput = externalExcitation = 0.0f;
            palmFilterState = transientNoiseState = 0.0f;

            currentArticulation = excitation.articulation;
            baseBrightness = targetBrightness = excitation.brightness;
            brightness = baseBrightness;
            decaySeconds = std::max (0.03f, excitation.decaySeconds);
            outputGain = 0.16f + excitation.velocity * 0.58f;
            pickupPosition = targetPickupPosition = excitation.pickupPosition;
            pickupAmount = targetPickupAmount = excitation.pickupAmount;
            stiffness = excitation.stiffness;
            palmMuted = excitation.articulation == GuitarArticulation::palmMute;
            palmAmount = 0.0f;
            palmContactPosition = excitation.palmPosition;
            pickHardness = excitation.pickHardness;
            stringGauge = excitation.stringGauge;
            pickPolarity = excitation.pickDirection < 0.0f ? -1.0f : 1.0f;
            pluckBloom = std::clamp (excitation.pluckBloom, 0.0f, 1.0f);
            fretNoise = std::clamp (excitation.fretNoise, 0.0f, 1.0f);
            shimmer = std::clamp (excitation.shimmer, 0.0f, 1.0f);

            if (excitation.articulation == GuitarArticulation::palmMute)
            {
                palmAmount = excitation.palmPressure;
                decaySeconds = std::min (decaySeconds, 0.66f - palmAmount * 0.52f);
                // Retain the mute's useful pitched level as the separate bridge thump is
                // shortened; this is a modest (<0.5 dB) redistribution, not extra distortion.
                outputGain *= 1.08f + palmAmount * 0.12f;
            }
            else if (excitation.articulation == GuitarArticulation::deadNote)
            {
                decaySeconds = std::min (decaySeconds, 0.075f);
                outputGain *= 0.88f;
            }
            else if (excitation.articulation == GuitarArticulation::harmonic)
            {
                decaySeconds = std::max (1.2f, decaySeconds * 0.8f);
                outputGain *= 0.74f;
            }
            targetPalmAmount = palmAmount;
            targetPalmPosition = palmContactPosition;
            updateArticulatedBrightness();
            feedbackScale = excitation.articulation == GuitarArticulation::deadNote ? 0.82f : 1.0f;
            samplesAlive = 0;
            setFrequencyImmediately (effectiveFrequency);

            rngState = excitation.seed != 0 ? excitation.seed : 1u;
            tensionCents = pluckBloom * (excitation.velocity * excitation.velocity)
                         * (0.45f + stringGauge * 0.55f) * 24.0f;
            tensionDecay = std::exp (-1.0f / std::max (1.0f, (float) sampleRate * 0.022f));
            const float hardHit = std::max (0.0f, (excitation.velocity - 0.72f) / 0.28f);
            buzzEnvelope = (excitation.articulation != GuitarArticulation::harmonic && fretNoise > 0.001f)
                ? fretNoise * hardHit * (0.35f + stringGauge * 0.65f) : 0.0f;
            buzzDecay = std::exp (-1.0f / std::max (1.0f, (float) sampleRate * 0.038f));
            buzzFilterState = 0.0f;
            slideNoiseEnvelope = 0.0f;
            slideBpLow = slideBpBand = 0.0f;
            shimmerPhase = 0.0f;
            const float beatHz = 0.65f + (1.0f - stringGauge) * 1.15f
                               + (float) (rngState & 7u) * 0.075f;
            shimmerPhaseDelta = 6.28318530718f * beatHz / (float) sampleRate;
            const float clickSeconds = 0.0014f + (1.0f - pickHardness) * 0.0038f;
            pickTransientEnvelope = excitation.velocity
                * (0.014f + pickHardness * 0.034f)
                * (palmAmount > 0.0f ? 1.0f : 0.56f);
            pickTransientDecay = std::exp (-1.0f
                / std::max (1.0f, (float) sampleRate * clickSeconds));
            bridgeTransientEnvelope = excitation.velocity
                * (palmAmount > 0.0f ? 0.028f + palmAmount * 0.045f : 0.010f);
            const float thumpSeconds = 0.008f + stringGauge * 0.012f
                + palmAmount * 0.008f;
            // A palm impact should finish before the muted string tail, not leave an unrelated
            // low sine ringing after an upper-fret note has died. Retain the clean-note response.
            bridgeTransientDecay = std::exp (-(palmMuted ? 3.0f : 1.0f)
                / std::max (1.0f, (float) sampleRate * thumpSeconds));
            bridgePhase = 0.0f;
            const float bridgeFrequency = std::clamp (
                effectiveFrequency * (0.68f + (1.0f - stringGauge) * 0.12f),
                52.0f, 145.0f);
            bridgePhaseDelta = 6.28318530718f * bridgeFrequency / (float) sampleRate;
            const int excitationLength = std::clamp ((int) std::ceil (currentDelay) + 4,
                                                      8, (int) buffer.size() - 4);

            // Fill samples behind the read head, then apply a pick-position comb.
            // The subtraction produces the familiar spectral notches of plucking a
            // string at a point instead of exciting every mode equally.
            float smoothedNoise = 0.0f;
            for (int lag = 0; lag < excitationLength; ++lag)
            {
                const float noise = randomBipolar();
                smoothedNoise += (noise - smoothedNoise)
                    * (0.10f + brightness * 0.58f + pickHardness * 0.26f);
                const float residual = preserveMutedEnergy
                    ? sampleAtLag (lag) * (0.06f + (1.0f - palmAmount) * 0.16f) : 0.0f;
                const float phase = (float) lag / std::max (1.0f, currentDelay);
                const float pitchedCore = palmAmount > 0.0f
                    ? std::sin (phase * 6.28318530718f) * excitation.velocity
                        * (0.035f + stringGauge * 0.075f)
                        * (0.40f + palmAmount * 0.60f)
                    : 0.0f;
                sampleAtLag (lag) = residual
                    + (smoothedNoise * excitation.velocity + pitchedCore) * pickPolarity;
            }

            const int pickLag = std::max (1, (int) std::lround (
                currentDelay * excitation.pickPosition));
            for (int lag = 0; lag + pickLag < excitationLength; ++lag)
                sampleAtLag (lag) -= sampleAtLag (lag + pickLag) * 0.82f;

            energy = 1.0f;
            samplesAlive = 0;
            active = true;
        }

        void setTargetFrequency (float frequency, float glideMilliseconds = 0.0f) noexcept
        {
            if (buffer.empty())
                return;
            targetPeriod = periodForFrequency (frequency);
            tuningCountdown = 0;
            if (glideMilliseconds <= 0.0f)
            {
                currentPeriod = targetPeriod;
                palmPole = palmFilterCoefficient (currentPeriod, palmPressureAtCurrentAge());
                currentDelay = tunedDelay (currentPeriod, palmPressureAtCurrentAge());
                tuningOffset = targetTuningOffset = currentPeriod - currentDelay;
                glideCoefficient = 1.0f;
            }
            else
            {
                const float samples = (float) sampleRate * glideMilliseconds * 0.001f;
                glideCoefficient = 1.0f - std::exp (-1.0f / std::max (1.0f, samples));
            }
        }

        // Retune the currently vibrating string without clearing its delay line. Hammer-ons and
        // pull-offs add a small deterministic fret/finger impulse; slides preserve the existing
        // energy and move the delay length continuously.
        void articulateLegato (float frequency, GuitarLegatoGesture gesture,
                               float velocity, float slideMilliseconds = 70.0f) noexcept
        {
            if (! active || buffer.empty())
                return;

            velocity = std::clamp (velocity, 0.0f, 1.0f);
            if (gesture == GuitarLegatoGesture::slide)
            {
                setTargetFrequency (frequency, std::clamp (slideMilliseconds, 8.0f, 250.0f));
                if (fretNoise > 0.001f)
                {
                    slideNoiseEnvelope = fretNoise * (0.30f + stringGauge * 0.70f)
                                       * (0.45f + 0.55f * velocity) * 0.042f;
                    const float squeakSeconds = std::clamp (slideMilliseconds * 0.00065f, 0.014f, 0.090f);
                    slideNoiseDecay = std::exp (-1.0f / std::max (1.0f, (float) sampleRate * squeakSeconds));
                    const float squeakHz = std::min ((float) sampleRate * 0.32f,
                                                     2350.0f + (1.0f - stringGauge) * 1050.0f);
                    slideBpF = 2.0f * std::sin (3.14159265f * squeakHz / (float) sampleRate);
                }
                return;
            }

            setTargetFrequency (frequency, gesture == GuitarLegatoGesture::hammerOn ? 3.5f : 5.0f);
            const float strength = velocity
                * (gesture == GuitarLegatoGesture::hammerOn ? 0.020f : -0.028f);
            externalExcitation = std::clamp (externalExcitation + strength, -0.12f, 0.12f);
            energy = std::max (energy, strength * strength);
        }

        void release (float releaseSeconds = 0.22f) noexcept
        {
            const float nextDecay = std::min (decaySeconds, std::max (0.025f, releaseSeconds));
            if (nextDecay >= decaySeconds) return;
            // Feedback damping takes a round trip to reach the output. Apply the extra decay
            // locally for that first circulation, then hold its gain while the loop takes over.
            // This matters at low A bent down two octaves: a cycle lasts longer than Release.
            releaseMultiplier *= std::exp (-6.90775528f / (float) sampleRate
                * (1.0f / nextDecay - 1.0f / decaySeconds));
            releaseRemaining = std::max (releaseRemaining, (int) std::ceil (currentDelay) + 4);
            decaySeconds = nextDecay;
        }

        void setBrightness (float newBrightness) noexcept
        {
            newBrightness = std::clamp (newBrightness, 0.0f, 1.0f);
            if (std::abs (newBrightness - targetBrightness) > 0.0f)
                tuningCountdown = 0;
            targetBrightness = newBrightness;
            if (! active)
            {
                baseBrightness = targetBrightness;
                updateArticulatedBrightness();
            }
        }

        void setPickup (float position, float amount) noexcept
        {
            targetPickupPosition = std::clamp (position, 0.03f, 0.48f);
            targetPickupAmount = std::clamp (amount, 0.0f, 1.0f);
            if (! active)
            {
                pickupPosition = targetPickupPosition;
                pickupAmount = targetPickupAmount;
            }
        }

        void setPalmContact (float newPressure, float newPosition) noexcept
        {
            if (! palmMuted)
                return;
            newPressure = std::clamp (newPressure, 0.0f, 1.0f);
            newPosition = std::clamp (newPosition, 0.025f, 0.24f);
            if (std::abs (newPressure - targetPalmAmount) > 0.0f
                || std::abs (newPosition - targetPalmPosition) > 0.0f)
                tuningCountdown = 0;
            targetPalmAmount = newPressure;
            targetPalmPosition = newPosition;
        }

        void injectSympatheticEnergy (float sample) noexcept
        {
            externalExcitation = std::clamp (externalExcitation + sample, -0.12f, 0.12f);
            if (! active && std::abs (externalExcitation) > 1.0e-7f)
            {
                active = true;
                samplesAlive = 0;
                energy = externalExcitation * externalExcitation;
            }
        }

        float render (float periodRatio = 1.0f) noexcept
        {
            if (! active || buffer.empty())
                return 0.0f;

            currentPeriod += (targetPeriod - currentPeriod) * glideCoefficient;
            baseBrightness += (targetBrightness - baseBrightness) * pickupSlew;
            palmAmount += (targetPalmAmount - palmAmount) * pickupSlew;
            palmContactPosition += (targetPalmPosition - palmContactPosition) * pickupSlew;
            updateArticulatedBrightness();
            const float pressure = palmPressureAtCurrentAge();
            if (--tuningCountdown <= 0)
            {
                palmPole = palmFilterCoefficient (currentPeriod, pressure);
                targetTuningOffset = currentPeriod - tunedDelay (currentPeriod, pressure);
                tuningCountdown = 32;
            }
            tuningOffset += (targetTuningOffset - tuningOffset) * 0.125f;
            float modulatedPeriod = currentPeriod * periodRatio;
            if (tensionCents > 1.0e-4f)
            {
                modulatedPeriod *= (1.0f - tensionCents * 0.00057762265f);
                tensionCents *= tensionDecay;
            }
            currentDelay = std::clamp (modulatedPeriod - tuningOffset,
                                       palmAmount > 0.0f ? 4.0f : 2.0f, (float) buffer.size() - 4.0f);
            const float delayed = readCubic (currentDelay);
            const float averaged = 0.5f * (delayed + previousDelayed);
            previousDelayed = delayed;

            // brightness=1 keeps the direct delayed sample; lower values lean on
            // the averaging filter and remove high harmonics each round trip.
            const float filtered = averaged + (delayed - averaged) * brightness;
            loopState += (filtered - loopState) * (0.64f + 0.30f * brightness);

            float loopSample = loopState;
            if (stiffness > 0.0f)
            {
                // A first-order all-pass adds frequency-dependent loop phase, a
                // compact approximation of stiff-string dispersion. Zero stiffness
                // bypasses it exactly for direct A/B and legacy tuning behavior.
                const float coefficient = 0.08f + stiffness * 0.58f;
                const float dispersed = -coefficient * loopSample
                                      + dispersionInput
                                      + coefficient * dispersionOutput;
                dispersionInput = loopSample;
                dispersionOutput = dispersed;
                loopSample = loopSample + (dispersed - loopSample) * stiffness;
            }

            if (palmAmount > 0.0f)
            {
                // A player's palm is a lossy second contact near the bridge, not merely a short
                // release envelope. High-frequency loss is strongest at impact and relaxes a
                // little as the hand settles, while the contact tap suppresses position-dependent
                // modes. Fundamental-phase compensation follows this changing contact.
                palmFilterState += (loopSample - palmFilterState) * palmPole;
                loopSample += (palmFilterState - loopSample) * pressure * 0.82f;
                const float contactDelay = std::clamp (
                    currentDelay * palmContactPosition, 2.0f, currentDelay - 2.0f);
                loopSample -= readCubic (contactDelay) * pressure
                    * (0.018f + palmContactPosition * 0.13f);
            }

            const float loopSeconds = currentDelay / (float) sampleRate;
            const float feedback = std::pow (0.001f, loopSeconds / decaySeconds) * feedbackScale;
            write (loopSample * std::min (0.99992f, feedback) + externalExcitation);
            externalExcitation = 0.0f;

            pickupPosition += (targetPickupPosition - pickupPosition) * pickupSlew;
            pickupAmount += (targetPickupAmount - pickupAmount) * pickupSlew;
            const float pickupTap = pickupAmount > 0.0f
                ? readCubic (currentDelay * pickupPosition) : 0.0f;
            const float pickupSignal = (delayed - pickupTap * (0.58f * pickupAmount))
                                     / (1.0f + 0.28f * pickupAmount);
            float sensed = pickupSignal;
            if (shimmer > 0.001f)
            {
                shimmerPhase += shimmerPhaseDelta;
                if (shimmerPhase >= 6.28318530718f) shimmerPhase -= 6.28318530718f;
                const float mod = std::sin (shimmerPhase);
                const float crossDelay = std::clamp (
                    currentDelay * (0.23f + 0.016f * mod), 2.0f, (float) buffer.size() - 4.0f);
                const float crossPlane = readCubic (crossDelay);
                sensed = (sensed + (crossPlane - sensed) * (shimmer * 0.14f))
                       * (1.0f + shimmer * 0.045f * std::sin (shimmerPhase * 1.37f));
            }

            float transient = 0.0f;
            if (pickTransientEnvelope > 1.0e-7f)
            {
                const float noise = randomBipolar();
                transientNoiseState += (noise - transientNoiseState)
                    * (0.20f + pickHardness * 0.54f);
                transient += (noise - transientNoiseState) * pickTransientEnvelope * pickPolarity;
                pickTransientEnvelope *= pickTransientDecay;
            }
            if (bridgeTransientEnvelope > 1.0e-7f)
            {
                bridgePhase += bridgePhaseDelta;
                transient += std::sin (bridgePhase) * bridgeTransientEnvelope;
                bridgeTransientEnvelope *= bridgeTransientDecay;
            }
            if (buzzEnvelope > 1.0e-5f)
            {
                const float absSig = std::abs (sensed);
                const float clipped = std::max (0.0f, absSig - 0.14f);
                const float buzzRaw = (sensed >= 0.0f ? clipped : -clipped);
                buzzFilterState += (buzzRaw - buzzFilterState)
                    * (1.0f - std::exp (-6.28318530718f * 1800.0f / (float) sampleRate));
                transient += (buzzRaw - buzzFilterState) * buzzEnvelope * 0.22f;
                buzzEnvelope *= buzzDecay;
            }
            if (slideNoiseEnvelope > 1.0e-6f)
            {
                const float white = randomBipolar();
                const float hp = white - slideBpLow - 0.28f * slideBpBand;
                slideBpBand += slideBpF * hp;
                slideBpLow += slideBpF * slideBpBand;
                transient += slideBpBand * slideNoiseEnvelope;
                slideNoiseEnvelope *= slideNoiseDecay;
            }
            const float rawOutput = sensed * outputGain + transient;

            // Keep the complete pickup signal—including the deliberately asymmetric pick and
            // bridge transients—centred before it reaches downstream pedals or amplifier stages.
            float output = rawOutput - dcInput + dcCoefficient * dcOutput;
            dcInput = rawOutput;
            dcOutput = output;

            if (releaseRemaining > 0)
            {
                releaseGain *= releaseMultiplier;
                --releaseRemaining;
                if (releaseRemaining == 0) releaseMultiplier = 1.0f;
            }
            output *= releaseGain;
            // A short output-only handover removes the discontinuity from replacing an already
            // vibrating string. It leaves excitation, pitch and the main pick transient intact.
            if (needsHandover)
            {
                handoverCorrection = lastOutput - output;
                handoverRemaining = handoverLength;
                needsHandover = false;
            }
            if (handoverRemaining > 0)
                output += handoverCorrection * (float) handoverRemaining-- / (float) handoverLength;

            energy += (output * output - energy) * 0.0008f;
            ++samplesAlive;
            if (samplesAlive > (int) (sampleRate * 0.08)
                && (energy < 1.0e-9f || samplesAlive > (int) (sampleRate * 12.0)))
                active = false;

            lastOutput = std::clamp (output, -1.5f, 1.5f);
            return lastOutput;
        }

        bool isActive() const noexcept        { return active; }
        float delayInSamples() const noexcept { return currentDelay; }

    private:
        int wrap (int index) const noexcept
        {
            const int size = (int) buffer.size();
            index %= size;
            return index < 0 ? index + size : index;
        }

        float& sampleAtLag (int lag) noexcept
        {
            return buffer[(size_t) wrap (writeIndex - 1 - lag)];
        }

        float readCubic (float delay) const noexcept
        {
            delay = std::clamp (delay, 2.0f, (float) buffer.size() - 4.0f);
            const float position = (float) writeIndex - delay;
            const float base = std::floor (position);
            const float t = position - base;
            const int i = (int) base;
            const float ym1 = buffer[(size_t) wrap (i - 1)];
            const float y0  = buffer[(size_t) wrap (i)];
            const float y1  = buffer[(size_t) wrap (i + 1)];
            const float y2  = buffer[(size_t) wrap (i + 2)];
            const float c1 = 0.5f * (y1 - ym1);
            const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
            const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
            return ((c3 * t + c2) * t + c1) * t + y0;
        }

        void write (float sample) noexcept
        {
            buffer[(size_t) writeIndex] = sample;
            writeIndex = (writeIndex + 1) % (int) buffer.size();
        }

        float periodForFrequency (float frequency) const noexcept
        {
            frequency = std::clamp (frequency, 10.0f, (float) sampleRate * 0.22f);
            return (float) sampleRate / frequency;
        }

        float palmPressureAtCurrentAge() const noexcept
        {
            const float age = std::min (1.0f, (float) samplesAlive
                / std::max (1.0f, (float) sampleRate * 0.11f));
            return palmAmount * (1.0f - age * 0.16f);
        }

        float palmFilterCoefficient (float period, float pressure) const noexcept
        {
            // Keep the accepted low-string contact at 48 kHz. Above A2, follow the played
            // fundamental so an upper-fret mute retains pitch instead of leaving only thump.
            // The rate conversion keeps the contact cutoff consistent at 44.1/48/96 kHz.
            const float reference = 0.055f + (1.0f - pressure) * 0.42f;
            const float frequency = (float) sampleRate / period;
            const float scale = (48000.0f / (float) sampleRate) * std::max (1.0f, frequency / 110.0f);
            return 1.0f - std::pow (1.0f - reference, scale);
        }

        float tunedDelay (float period, float pressure) const noexcept
        {
            // Solve the loop's fundamental phase condition, rather than assuming every tone
            // and palm setting adds half a sample. The second contact is a feedback branch:
            // g H(z) z^-D = 1 + g c z^-contact. Three bounded iterations account for its delay.
            // Called at a voice-local control rate; the correction is smoothed between updates.
            using Complex = std::complex<double>;
            const double omega = 6.283185307179586 / (double) period;
            const Complex z (std::cos (omega), -std::sin (omega));
            const double bright = (double) brightness;
            const double pole = 0.64 + 0.30 * bright;
            Complex response = ((1.0 + bright) * 0.5 + (1.0 - bright) * 0.5 * z)
                             * pole / (1.0 - (1.0 - pole) * z);
            if (stiffness > 0.0f)
            {
                const double coefficient = 0.08 + (double) stiffness * 0.58;
                response *= 1.0 - (double) stiffness
                          + (double) stiffness * (z - coefficient) / (1.0 - coefficient * z);
            }
            if (pressure > 0.0f)
            {
                const double coefficient = (double) palmFilterCoefficient (period, pressure);
                response *= 1.0 - (double) pressure * 0.82
                          + (double) pressure * 0.82 * coefficient
                            / (1.0 - (1.0 - coefficient) * z);
            }
            const double phase = std::arg (response);
            double delay = (double) period + phase / omega;
            if (pressure > 0.0f)
                for (int iteration = 0; iteration < 3; ++iteration)
                {
                    delay = std::max (4.0, delay);
                    const double contact = std::clamp (delay * (double) palmContactPosition,
                                                       2.0, delay - 2.0);
                    const double gain = std::min (0.99992,
                        std::pow (0.001, delay / sampleRate / (double) decaySeconds)
                            * (double) feedbackScale);
                    const double loss = (double) pressure
                                      * (0.018 + (double) palmContactPosition * 0.13);
                    const Complex branch = 1.0 + gain * loss
                        * Complex (std::cos (omega * contact), -std::sin (omega * contact));
                    delay = (double) period + (phase - std::arg (branch)) / omega;
                }
            return std::clamp ((float) delay, palmAmount > 0.0f ? 4.0f : 2.0f,
                               (float) buffer.size() - 4.0f);
        }

        void setFrequencyImmediately (float frequency) noexcept
        {
            currentPeriod = targetPeriod = periodForFrequency (frequency);
            palmPole = palmFilterCoefficient (currentPeriod, palmPressureAtCurrentAge());
            currentDelay = tunedDelay (currentPeriod, palmPressureAtCurrentAge());
            tuningOffset = targetTuningOffset = currentPeriod - currentDelay;
            tuningCountdown = 32;
            glideCoefficient = 1.0f;
        }

        void updateArticulatedBrightness() noexcept
        {
            brightness = baseBrightness;
            if (currentArticulation == GuitarArticulation::palmMute)
                brightness *= 0.78f - palmAmount * 0.30f;
            else if (currentArticulation == GuitarArticulation::deadNote)
                brightness *= 0.62f;
            else if (currentArticulation == GuitarArticulation::harmonic)
                brightness = std::min (1.0f, brightness * 1.18f);
        }

        float randomBipolar() noexcept
        {
            rngState ^= rngState << 13;
            rngState ^= rngState >> 17;
            rngState ^= rngState << 5;
            return (float) (rngState & 0x00ffffffu) * (2.0f / 16777215.0f) - 1.0f;
        }

        std::vector<float> buffer;
        double sampleRate = 48000.0;
        int writeIndex = 0;
        int samplesAlive = 0;
        int handoverLength = 36, handoverRemaining = 0, releaseRemaining = 0;
        float lastOutput = 0.0f, handoverCorrection = 0.0f;
        float releaseGain = 1.0f, releaseMultiplier = 1.0f;
        bool needsHandover = false;
        std::uint32_t rngState = 1;
        float currentDelay = 100.0f, currentPeriod = 100.0f, targetPeriod = 100.0f;
        float tuningOffset = 0.0f, targetTuningOffset = 0.0f, glideCoefficient = 1.0f;
        int tuningCountdown = 0;
        float dcCoefficient = 0.9984f;
        float previousDelayed = 0.0f, loopState = 0.0f;
        float dcInput = 0.0f, dcOutput = 0.0f;
        float dispersionInput = 0.0f, dispersionOutput = 0.0f, externalExcitation = 0.0f;
        float palmFilterState = 0.0f, palmAmount = 0.0f, palmContactPosition = 0.05f, palmPole = 0.475f;
        float pickHardness = 0.68f, pickPolarity = 1.0f, stringGauge = 0.5f;
        float pluckBloom = 0.0f, fretNoise = 0.0f, shimmer = 0.0f;
        float tensionCents = 0.0f, tensionDecay = 0.999f;
        float buzzEnvelope = 0.0f, buzzDecay = 0.999f, buzzFilterState = 0.0f;
        float slideNoiseEnvelope = 0.0f, slideNoiseDecay = 0.999f;
        float slideBpLow = 0.0f, slideBpBand = 0.0f, slideBpF = 0.35f;
        float shimmerPhase = 0.0f, shimmerPhaseDelta = 0.0f;
        float transientNoiseState = 0.0f, pickTransientEnvelope = 0.0f;
        float bridgeTransientEnvelope = 0.0f, bridgePhase = 0.0f;
        float pickTransientDecay = 0.0f, bridgeTransientDecay = 0.0f;
        float bridgePhaseDelta = 0.0f;
        float baseBrightness = 0.7f, brightness = 0.7f;
        float targetBrightness = 0.7f, targetPalmAmount = 0.0f, targetPalmPosition = 0.05f;
        float decaySeconds = 3.5f, outputGain = 0.5f;
        float pickupPosition = 0.14f, pickupAmount = 0.0f, stiffness = 0.0f;
        float targetPickupPosition = 0.14f, targetPickupAmount = 0.0f, pickupSlew = 1.0f;
        float feedbackScale = 1.0f, energy = 0.0f;
        GuitarArticulation currentArticulation = GuitarArticulation::sustain;
        bool active = false, palmMuted = false;
    };

    // Fixed-storage linear ramp for the JUCE-independent body and coupling models. Repeated
    // block updates to an unchanged target must not restart a transition.
    class GuitarControlRamp
    {
    public:
        void set (float value, int samples, bool immediately = false) noexcept
        {
            if (immediately)
            { current = target = value; remaining = 0; step = 0.0f; return; }
            if (std::abs (value - target) <= 0.0f) return;
            target = value;
            remaining = std::max (1, samples);
            step = (target - current) / (float) remaining;
        }
        float next() noexcept
        {
            if (remaining > 0)
            {
                current += step;
                if (--remaining == 0) current = target;
            }
            return current;
        }
    private:
        float current = 0.0f, target = 0.0f, step = 0.0f;
        int remaining = 0;
    };

    // Three resonant modes after the string/pickup. Coefficients and mix ramp for 10 ms;
    // zero amount is exact dry output, but the resonators stay warm instead of freezing a tail.
    class ModeledGuitarBody
    {
    public:
        void prepare (double newSampleRate)
        {
            sampleRate = std::max (8000.0, newSampleRate);
            rampSamples = std::max (1, (int) std::lround (sampleRate * 0.01));
            hasProcessed = false;
            update (true);
            amountRamp.set (amount, rampSamples, true);
            materialRamp.set (material, rampSamples, true);
            reset();
        }

        void setCharacter (float newSize, float newMaterial, float newAmount)
        {
            const bool changed = std::abs (size - std::clamp (newSize, 0.0f, 1.0f)) > 0.0f
                              || std::abs (material - std::clamp (newMaterial, 0.0f, 1.0f)) > 0.0f;
            size = std::clamp (newSize, 0.0f, 1.0f);
            material = std::clamp (newMaterial, 0.0f, 1.0f);
            amount = std::clamp (newAmount, 0.0f, 1.0f);
            if (changed || ! hasProcessed) update (! hasProcessed);
            amountRamp.set (amount, rampSamples, ! hasProcessed);
            materialRamp.set (material, rampSamples, ! hasProcessed);
        }

        void reset() noexcept
        {
            for (auto& mode : modes)
                mode.reset();
        }

        float process (float input) noexcept
        {
            hasProcessed = true;
            const float currentAmount = amountRamp.next(), currentMaterial = materialRamp.next();
            const float resonant = modes[0].process (input) * 1.05f
                                 + modes[1].process (input) * 0.72f
                                 + modes[2].process (input) * (0.35f + currentMaterial * 0.30f);
            return input * (1.0f - currentAmount * 0.16f) + resonant * currentAmount;
        }

    private:
        struct Resonator
        {
            void set (double rate, float frequency, float q, int samples, bool immediately)
            {
                const float omega = 6.28318530718f * frequency / (float) rate;
                const float alpha = std::sin (omega) / (2.0f * q);
                const float a0 = 1.0f + alpha;
                b0Ramp.set (alpha / a0, samples, immediately);
                a1Ramp.set (-2.0f * std::cos (omega) / a0, samples, immediately);
                a2Ramp.set ((1.0f - alpha) / a0, samples, immediately);
            }

            void reset() noexcept { z1 = z2 = 0.0f; }

            float process (float input) noexcept
            {
                const float b0 = b0Ramp.next(), b1 = 0.0f, b2 = -b0;
                const float a1 = a1Ramp.next(), a2 = a2Ramp.next();
                const float output = b0 * input + z1;
                z1 = b1 * input - a1 * output + z2;
                z2 = b2 * input - a2 * output;
                return output;
            }

            GuitarControlRamp b0Ramp, a1Ramp, a2Ramp;
            float z1 = 0.0f, z2 = 0.0f;
        };

        void update (bool immediately)
        {
            const float q = 2.1f + material * 3.8f;
            modes[0].set (sampleRate, 132.0f - size * 42.0f, q, rampSamples, immediately);
            modes[1].set (sampleRate, 238.0f - size * 58.0f, q * 1.18f, rampSamples, immediately);
            modes[2].set (sampleRate, 410.0f - size * 105.0f, q * 0.86f, rampSamples, immediately);
        }

        std::array<Resonator, 3> modes;
        double sampleRate = 48000.0;
        float size = 0.5f, material = 0.5f, amount = 0.0f;
        GuitarControlRamp amountRamp, materialRamp;
        int rampSamples = 480;
        bool hasProcessed = false;
    };

    struct FrettedNote
    {
        int midiNote = 60;
        int stringIndex = 0; // 0 = low E, 5 = high E
        int fret = 0;
    };

    struct GuitarVoicing
    {
        std::array<FrettedNote, 6> notes {};
        int count = 0;
        bool valid = false;
    };

    class GuitarFretboard
    {
    public:
        static constexpr std::array<int, 6> standardTuning { 40, 45, 50, 55, 59, 64 };

        void setTuning (std::array<int, 6> newTuning) noexcept
        {
            tuning = newTuning;
        }

        const std::array<int, 6>& getTuning() const noexcept { return tuning; }

        GuitarVoicing voiceExactChord (const int* midiNotes, int noteCount,
                                       const std::array<int, 6>& previousFrets = {
                                           -1, -1, -1, -1, -1, -1 }) const noexcept
        {
            GuitarVoicing result;
            if (midiNotes == nullptr || noteCount <= 0 || noteCount > 6)
                return result;

            Search search;
            search.count = noteCount;
            search.previousFrets = previousFrets;
            search.tuning = tuning;
            for (int i = 0; i < noteCount; ++i)
                search.sortedNotes[(size_t) i] = midiNotes[i];
            std::sort (search.sortedNotes.begin(), search.sortedNotes.begin() + noteCount);
            // Ordered six-note assignments have only one possible string layout. Avoid
            // recursively searching prefixes that cannot leave room for all six notes.
            if (noteCount == 6)
            {
                for (int string = 0; string < 6; ++string)
                {
                    const int note = search.sortedNotes[(size_t) string];
                    const int fret = note - tuning[(size_t) string];
                    if (fret < 0 || fret > 24) return {};
                    result.notes[(size_t) string] = { note, string, fret };
                }
                result.count = 6;
                result.valid = true;
                return result;
            }
            visit (search, 0, -1);
            return search.best;
        }

        // MIDI can describe more notes than a physical six-string instrument can sound. Reduce
        // oversized input deterministically to a playable six-note voicing, favouring the bass,
        // melody, an even harmonic spread and short movement from the previous shape.
        GuitarVoicing voicePlayableChord (const int* midiNotes, int noteCount,
                                          const std::array<int, 6>& previousFrets = {
                                              -1, -1, -1, -1, -1, -1 }) const noexcept
        {
            GuitarVoicing empty;
            if (midiNotes == nullptr || noteCount <= 0)
                return empty;

            std::array<int, 128> sorted {};
            const int boundedCount = std::min (noteCount, (int) sorted.size());
            std::copy_n (midiNotes, boundedCount, sorted.begin());
            std::sort (sorted.begin(), sorted.begin() + boundedCount);

            std::array<int, 128> playable {};
            int playableCount = 0;
            for (int i = 0; i < boundedCount; ++i)
            {
                const int note = sorted[(size_t) i];
                if (i > 0 && note == sorted[(size_t) (i - 1)])
                    continue;
                bool fits = false;
                for (const int openNote : tuning)
                    fits = fits || (note >= openNote && note <= openNote + 24);
                if (fits)
                    playable[(size_t) playableCount++] = note;
            }

            if (playableCount == 0)
                return empty;
            if (playableCount <= 6)
            {
                const auto exact = voiceExactChord (playable.data(), playableCount, previousFrets);
                if (exact.valid)
                    return exact;
            }

            // Bound the subset search to C(16, 6) = 8008 candidates. For unusually dense MIDI
            // clusters, preserve both extremes and sample the inner pitch range evenly.
            std::array<int, 16> candidates {};
            const int candidateCount = std::min (playableCount, (int) candidates.size());
            for (int i = 0; i < candidateCount; ++i)
            {
                const int source = playableCount <= candidateCount ? i
                    : (int) std::lround ((double) i * (double) (playableCount - 1)
                                        / (double) (candidateCount - 1));
                candidates[(size_t) i] = playable[(size_t) source];
            }

            GuitarVoicing best;
            float bestCost = std::numeric_limits<float>::max();
            auto evaluate = [&] (const std::array<int, 6>& indices, int voiceCount)
            {
                std::array<int, 6> notes {};
                for (int i = 0; i < voiceCount; ++i)
                    notes[(size_t) i] = candidates[(size_t) indices[(size_t) i]];
                const auto voiced = voiceExactChord (notes.data(), voiceCount, previousFrets);
                if (! voiced.valid)
                    return;

                float cost = indices[0] == 0 ? 0.0f : 24.0f;
                cost += indices[(size_t) (voiceCount - 1)] == candidateCount - 1 ? 0.0f : 14.0f;
                int minimumFret = 24, maximumFret = 0;
                for (int i = 0; i < voiceCount; ++i)
                {
                    const float target = voiceCount > 1
                        ? (float) i * (float) (candidateCount - 1) / (float) (voiceCount - 1)
                        : 0.0f;
                    cost += std::abs ((float) indices[(size_t) i] - target) * 0.75f;
                    const auto& fretted = voiced.notes[(size_t) i];
                    minimumFret = std::min (minimumFret, fretted.fret);
                    maximumFret = std::max (maximumFret, fretted.fret);
                    const int oldFret = previousFrets[(size_t) fretted.stringIndex];
                    if (oldFret >= 0)
                        cost += (float) std::abs (fretted.fret - oldFret) * 0.7f;
                    cost += (float) fretted.fret * 0.025f;
                }
                cost += (float) std::max (0, maximumFret - minimumFret - 4) * 4.0f;
                if (cost < bestCost)
                {
                    bestCost = cost;
                    best = voiced;
                }
            };

            std::array<int, 6> selection {};
            auto visit = [&] (auto&& self, int depth, int start, int voiceCount) -> void
            {
                if (depth == voiceCount)
                {
                    evaluate (selection, voiceCount);
                    return;
                }
                const int remaining = voiceCount - depth;
                for (int candidate = start; candidate <= candidateCount - remaining; ++candidate)
                {
                    // Six notes must use all six strings in pitch order. Reject an impossible
                    // prefix before enumerating its suffixes; valid subsets keep their original
                    // lexicographic order and identical scoring/tie-breaking.
                    if (voiceCount == 6)
                    {
                        const int fret = candidates[(size_t) candidate] - tuning[(size_t) depth];
                        if (fret < 0 || fret > 24) continue;
                    }
                    selection[(size_t) depth] = candidate;
                    self (self, depth + 1, candidate + 1, voiceCount);
                }
            };

            for (int voiceCount = std::min (6, candidateCount); voiceCount >= 1; --voiceCount)
            {
                best = {};
                bestCost = std::numeric_limits<float>::max();
                visit (visit, 0, 0, voiceCount);
                if (best.valid)
                    return best;
            }
            return empty;
        }

    private:
        struct Search
        {
            std::array<int, 6> sortedNotes {};
            std::array<int, 6> previousFrets {};
            std::array<int, 6> tuning { standardTuning };
            GuitarVoicing current, best;
            int count = 0;
            float bestCost = std::numeric_limits<float>::max();
        };

        static void visit (Search& search, int depth, int previousString) noexcept
        {
            if (depth == search.count)
            {
                int minFret = 24, maxFret = 0;
                float cost = 0.0f;
                bool hasFretted = false;
                for (int i = 0; i < search.count; ++i)
                {
                    const auto& note = search.current.notes[(size_t) i];
                    if (note.fret > 0)
                    {
                        minFret = std::min (minFret, note.fret);
                        maxFret = std::max (maxFret, note.fret);
                        hasFretted = true;
                    }
                    const int oldFret = search.previousFrets[(size_t) note.stringIndex];
                    if (oldFret >= 0)
                        cost += (float) std::abs (note.fret - oldFret) * 0.7f;
                    cost += (float) note.fret * 0.025f;
                }
                if (hasFretted)
                    cost += (float) std::max (0, maxFret - minFret - 4) * 4.0f;
                if (cost < search.bestCost)
                {
                    search.bestCost = cost;
                    search.best = search.current;
                    search.best.count = search.count;
                    search.best.valid = true;
                }
                return;
            }

            const int note = search.sortedNotes[(size_t) depth];
            for (int string = previousString + 1; string <= 6 - (search.count - depth); ++string)
            {
                const int fret = note - search.tuning[(size_t) string];
                if (fret < 0 || fret > 24)
                    continue;
                search.current.notes[(size_t) depth] = { note, string, fret };
                search.current.count = depth + 1;
                visit (search, depth + 1, string);
            }
        }

        std::array<int, 6> tuning { standardTuning };
    };

    enum class StrumDirection { down = 0, up };

    struct GuitarTrigger
    {
        FrettedNote note;
        int sampleOffset = 0;
        float velocityScale = 1.0f;
    };

    struct GuitarTriggerList
    {
        std::array<GuitarTrigger, 6> triggers {};
        int count = 0;
    };

    inline GuitarTriggerList scheduleGuitarStrum (const GuitarVoicing& voicing,
                                                   int spreadSamples,
                                                   StrumDirection direction,
                                                   float timingVariation = 0.0f,
                                                   std::uint32_t seed = 1) noexcept
    {
        GuitarTriggerList result;
        if (! voicing.valid || voicing.count <= 0)
            return result;

        result.count = voicing.count;
        spreadSamples = std::max (0, spreadSamples);
        timingVariation = std::clamp (timingVariation, 0.0f, 1.0f);
        int previousOffset = -1;
        for (int i = 0; i < voicing.count; ++i)
        {
            const int source = direction == StrumDirection::down ? i : voicing.count - 1 - i;
            const float phase = voicing.count > 1 ? (float) i / (float) (voicing.count - 1) : 0.0f;
            int offset = (int) std::lround (phase * (float) spreadSamples);
            if (i > 0 && timingVariation > 0.0f && spreadSamples > 0)
            {
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                const float random = (float) (seed & 0xffffu) / 32767.5f - 1.0f;
                const float step = (float) spreadSamples
                                 / (float) std::max (1, voicing.count - 1);
                offset += (int) std::lround (random * step * timingVariation * 0.22f);
            }
            offset = std::clamp (offset, previousOffset + 1, spreadSamples + i);
            previousOffset = offset;
            const float accent = direction == StrumDirection::down
                                     ? 1.04f - phase * 0.10f : 0.96f + phase * 0.08f;
            result.triggers[(size_t) i] = { voicing.notes[(size_t) source], offset, accent };
        }
        return result;
    }

    inline float guitarMidiFrequency (int midiNote) noexcept
    {
        return 440.0f * std::pow (2.0f, ((float) midiNote - 69.0f) / 12.0f);
    }

    class ModeledGuitarBank
    {
    public:
        void prepare (double sampleRate)
        {
            couplingRampSamples = std::max (1, (int) std::lround (std::max (8000.0, sampleRate) * 0.01));
            couplingRamp.set (coupling, couplingRampSamples, true);
            hasRendered = false;
            for (int string = 0; string < 6; ++string)
            {
                // Low A with the full -24-semitone bend reaches 13.75 Hz. Reserve its delay
                // up front; changing register or bending must never resize on the callback.
                strings[(size_t) string].prepare (sampleRate, 10.0f);
                strings[(size_t) string].setTargetFrequency (
                    guitarMidiFrequency (openNotes[(size_t) string]));
            }
        }

        void reset() noexcept
        {
            for (int string = 0; string < 6; ++string)
            {
                strings[(size_t) string].reset();
                strings[(size_t) string].setTargetFrequency (
                    guitarMidiFrequency (openNotes[(size_t) string]));
            }
        }

        void setOpenTuning (std::array<int, 6> tuning) noexcept
        {
            openNotes = tuning;
            for (int string = 0; string < 6; ++string)
                if (! strings[(size_t) string].isActive())
                    strings[(size_t) string].setTargetFrequency (
                        guitarMidiFrequency (openNotes[(size_t) string]));
        }

        void setCoupling (float newCoupling) noexcept
        {
            coupling = std::clamp (newCoupling, 0.0f, 1.0f);
            couplingRamp.set (coupling, couplingRampSamples, ! hasRendered);
        }

        void trigger (int stringIndex, int midiNote, GuitarExcitation excitation) noexcept
        {
            if (stringIndex < 0 || stringIndex >= 6)
                return;
            strings[(size_t) stringIndex].trigger (guitarMidiFrequency (midiNote), excitation);
        }

        std::array<float, 6> render (float periodRatio = 1.0f) noexcept
        {
            hasRendered = true;
            const float currentCoupling = couplingRamp.next();
            std::array<float, 6> output {};
            float sum = 0.0f;
            for (int string = 0; string < 6; ++string)
            {
                output[(size_t) string] = strings[(size_t) string].render (periodRatio);
                sum += output[(size_t) string];
            }
            if (currentCoupling > 0.0f)
            {
                const float gain = currentCoupling * 0.0035f;
                for (int string = 0; string < 6; ++string)
                    strings[(size_t) string].injectSympatheticEnergy (
                        (sum - output[(size_t) string]) * gain);
            }
            return output;
        }

        ModeledGuitarString& string (int index) noexcept
        {
            return strings[(size_t) std::clamp (index, 0, 5)];
        }

    private:
        std::array<ModeledGuitarString, 6> strings;
        std::array<int, 6> openNotes { 40, 45, 50, 55, 59, 64 };
        float coupling = 0.0f;
        GuitarControlRamp couplingRamp;
        int couplingRampSamples = 480;
        bool hasRendered = false;
    };
}
