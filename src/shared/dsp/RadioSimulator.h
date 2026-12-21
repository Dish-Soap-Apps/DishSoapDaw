#pragma once

#include "AntialiasedNonlinearity.h"
#include "Biquad.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace dishsoap::dsp
{
    enum class RadioModel { am = 0, fm, cb, walkieTalkie, shortwave, intercom, custom };

    struct RadioParams
    {
        RadioModel model = RadioModel::fm;
        float lowCutHz = 80.0f;
        float highCutHz = 15000.0f;
        float drive = 0.15f;
        float compression = 0.35f;
        float noise = 0.03f;
        float staticAmount = 0.02f;
        float hum = 0.0f;
        float flutter = 0.05f;
        float tuning = 0.0f;       // -1..1, off-station heterodyne/fading
        float distance = 0.0f;
        float squelch = 0.0f;
    };

    struct RadioFrame
    {
        float left = 0.0f, right = 0.0f;
        float signalStrength = 0.0f;
        float carrier = 0.0f;
        bool squelched = false;
    };

    class RadioSimulator
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = std::max (1.0, newSampleRate);
            // The receiver's noise falls 80 dB in about half a second once
            // the input goes silent.
            presenceRelease = (float) std::exp (std::log (1.0e-4) / (0.5 * sampleRate));
            envAttackCoeff  = 1.0f - std::exp (-1.0f / (0.00188f * (float) sampleRate));
            envReleaseCoeff = 1.0f - std::exp (-1.0f / (0.0189f  * (float) sampleRate));
            gateOpenCoeff   = 1.0f - std::exp (-1.0f / (0.00064f * (float) sampleRate));
            gateCloseCoeff  = 1.0f - std::exp (-1.0f / (0.00647f * (float) sampleRate));
            lastLow = lastHigh = -1.0f;
            reset();
            updateFilters (80.0f, 15000.0f);
        }

        void reset() noexcept
        {
            for (auto& f : highpass) f.reset();
            for (auto& f : lowpass) f.reset();
            envelope = gate = presence = 0.0f;
            carrierPhase = flutterPhase = humPhase = 0.0;
            burstSamples = 0;
            rngState = 0x91e10da5u;
            for (auto& saturation : driveSaturation) saturation.reset();
            for (auto& saturation : characterSaturation) saturation.reset();
        }

        RadioFrame process (float inputL, float inputR, const RadioParams& raw) noexcept
        {
            RadioParams p = raw;
            p.lowCutHz = std::clamp (p.lowCutHz, 20.0f, (float) sampleRate * 0.40f);
            p.highCutHz = std::clamp (p.highCutHz, p.lowCutHz + 50.0f,
                                      (float) sampleRate * 0.48f);
            p.drive = clamp01 (p.drive);
            p.compression = clamp01 (p.compression);
            p.noise = clamp01 (p.noise);
            p.staticAmount = clamp01 (p.staticAmount);
            p.hum = clamp01 (p.hum);
            p.flutter = clamp01 (p.flutter);
            p.tuning = std::clamp (p.tuning, -1.0f, 1.0f);
            p.distance = clamp01 (p.distance);
            p.squelch = clamp01 (p.squelch);
            updateFilters (p.lowCutHz, p.highCutHz);

            const bool mono = p.model != RadioModel::fm && p.model != RadioModel::custom;
            float x[2] { inputL, inputR };
            if (mono)
                x[0] = x[1] = (inputL + inputR) * 0.5f;

            const float detector = std::max (std::abs (x[0]), std::abs (x[1]));

            // Everything the receiver adds (hiss, static, whistle, hum) rides on
            // the programme: it fades out after the input stops, instead of
            // hissing under every silent stretch of a track and keeping an
            // export's automatic tail running to its limit.
            if (detector > 1.0e-4f)
                presence = 1.0f;
            else
                presence = presence > 1.0e-4f ? presence * presenceRelease : 0.0f;

            const float envCoeff = detector > envelope ? envAttackCoeff : envReleaseCoeff;
            envelope += envCoeff * (detector - envelope);

            const auto character = modelCharacter (p.model);
            // Each model has a least amount of compression and drive. The
            // controls run from that amount up to full, so the whole of each
            // dial does something whatever the model.
            const float compression = character.compressionFloor
                                    + std::clamp (p.compression, 0.0f, 1.0f) * (1.0f - character.compressionFloor);
            const float threshold = 0.10f;
            const float compGain = envelope > threshold
                ? std::pow (envelope / threshold, -compression * 0.82f) : 1.0f;
            const float driveAmount = character.driveFloor
                                    + std::clamp (p.drive, 0.0f, 1.0f) * (1.0f - character.driveFloor);
            const float driveGain = 1.0f + 10.0f * driveAmount;
            const float driveNorm = std::max (0.001f, std::tanh (driveGain));

            const float tuningAbs = std::abs (p.tuning);
            const float distance = clamp01 (p.distance + character.distanceFloor);
            const double flutterHz = 0.18 + p.flutter * 7.0 + distance * 1.7;
            flutterPhase = wrapPhase (flutterPhase + flutterHz / sampleRate);
            const float flutterWave = std::sin (
                (float) (flutterPhase * 2.0 * 3.14159265358979323846));

            const double carrierHz = 180.0 + tuningAbs * 1850.0
                                   + (p.model == RadioModel::shortwave ? 420.0 : 0.0);
            carrierPhase = wrapPhase (carrierPhase + carrierHz / sampleRate);
            const float carrier = std::sin (
                (float) (carrierPhase * 2.0 * 3.14159265358979323846));

            humPhase = wrapPhase (humPhase + 60.0 / sampleRate);
            const float humWave = std::sin (
                (float) (humPhase * 2.0 * 3.14159265358979323846))
                                + 0.35f * std::sin (
                (float) (humPhase * 4.0 * 3.14159265358979323846));

            const float squelchThreshold = p.squelch <= 0.001f
                ? 0.0f : std::pow (10.0f, (-72.0f + p.squelch * 45.0f) / 20.0f);
            const float gateTarget = envelope >= squelchThreshold ? 1.0f : 0.0f;
            if (p.squelch <= 0.001f)
                gate = 1.0f;
            else
            {
                const float gateCoeff = gateTarget > gate ? gateOpenCoeff : gateCloseCoeff;
                gate += gateCoeff * (gateTarget - gate);
            }

            // A model's own hiss and static, and what Distance adds, come in
            // with the Noise and Static knobs over their first 5 %: at zero
            // the receiver adds none.
            const float noiseKnob  = std::min (1.0f, p.noise * 20.0f);
            const float staticKnob = std::min (1.0f, p.staticAmount * 20.0f);
            const float staticRate = p.staticAmount * p.staticAmount
                                   + (character.staticFloor + distance * 0.12f) * staticKnob;
            if (burstSamples <= 0 && uniform() < staticRate * 7.0f / (float) sampleRate)
                burstSamples = std::max (1, (int) ((8.0f + uniform() * (20.0f + staticRate * 180.0f))
                                                   * (float) (sampleRate / 44100.0)));
            float burst = 0.0f;
            if (burstSamples > 0)
            {
                --burstSamples;
                burst = bipolar() * (0.18f + staticRate * 0.75f);
            }

            RadioFrame out;
            for (int ch = 0; ch < 2; ++ch)
            {
                float wet = x[ch] * compGain;
                if (driveAmount > 0.0001f)
                    wet = driveSaturation[(size_t) ch].process (
                        wet, driveGain, 1.0f / driveNorm);
                else
                    driveSaturation[(size_t) ch].reset();
                if (p.model == RadioModel::cb || p.model == RadioModel::walkieTalkie)
                    wet = characterSaturation[(size_t) ch].process (
                        wet, 1.6f + character.driveFloor * 4.0f);

                // Hiss, static and the heterodyne whistle pass through the
                // receiver's band-pass like the programme does, so High Cut
                // limits them too.
                const float hissAmount = p.noise * 0.22f
                                       + (character.noiseFloor
                                          + distance * (p.model == RadioModel::fm ? 0.18f : 0.12f))
                                         * noiseKnob;
                const float hiss = bipolar() * hissAmount;
                const float whistle = carrier * tuningAbs * (0.025f + distance * 0.06f);
                wet += (hiss + burst + whistle) * presence;
                wet = highpass[(size_t) ch].process (wet);
                wet = lowpass [(size_t) ch].process (wet);

                const float fadeDepth = distance * 0.48f + character.fadeFloor
                                      + p.flutter * 0.18f;
                const float fading = 1.0f - fadeDepth * (0.5f + 0.5f * flutterWave);
                wet *= std::max (0.05f, fading);

                if (p.model == RadioModel::am || p.model == RadioModel::shortwave)
                    wet *= 1.0f - (0.10f + distance * 0.35f) * std::abs (carrier);
                wet += humWave * p.hum * 0.055f * presence;   // mains hum, after the speaker filter
                wet *= gate;
                out.left = ch == 0 ? wet : out.left;
                out.right = ch == 1 ? wet : out.right;
            }

            out.signalStrength = std::clamp (envelope * 3.0f * (1.0f - distance * 0.65f),
                                             0.0f, 1.0f);
            out.carrier = carrier;
            out.squelched = gate < 0.08f;
            return out;
        }

    private:
        struct Character
        {
            float driveFloor, compressionFloor, noiseFloor;
            float staticFloor, distanceFloor, fadeFloor;
        };

        static Character modelCharacter (RadioModel model) noexcept
        {
            switch (model)
            {
                case RadioModel::am:          return { 0.18f, 0.45f, 0.012f, 0.006f, 0.04f, 0.05f };
                case RadioModel::fm:          return { 0.06f, 0.20f, 0.004f, 0.001f, 0.00f, 0.01f };
                case RadioModel::cb:          return { 0.35f, 0.72f, 0.020f, 0.010f, 0.08f, 0.08f };
                case RadioModel::walkieTalkie:return { 0.48f, 0.82f, 0.030f, 0.020f, 0.12f, 0.10f };
                case RadioModel::shortwave:   return { 0.24f, 0.58f, 0.028f, 0.026f, 0.18f, 0.20f };
                case RadioModel::intercom:    return { 0.40f, 0.75f, 0.014f, 0.005f, 0.04f, 0.03f };
                case RadioModel::custom:      return { 0.00f, 0.00f, 0.000f, 0.000f, 0.00f, 0.00f };
            }
            return {};
        }

        static float clamp01 (float x) noexcept { return std::clamp (x, 0.0f, 1.0f); }
        static double wrapPhase (double phase) noexcept
        {
            return phase >= 1.0 ? phase - std::floor (phase) : phase;
        }

        uint32_t nextRandom() noexcept
        {
            uint32_t x = rngState;
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            rngState = x;
            return x;
        }
        float uniform() noexcept { return (float) (nextRandom() & 0x00ffffffu) / 16777216.0f; }
        float bipolar() noexcept { return uniform() * 2.0f - 1.0f; }

        void updateFilters (float low, float high) noexcept
        {
            if (std::abs (low - lastLow) < 0.5f && std::abs (high - lastHigh) < 0.5f)
                return;
            for (int ch = 0; ch < 2; ++ch)
            {
                highpass[(size_t) ch].makeHighpass (sampleRate, low, 0.707f);
                lowpass [(size_t) ch].makeLowpass  (sampleRate, high, 0.707f);
            }
            lastLow = low;
            lastHigh = high;
        }

        double sampleRate = 44100.0;
        std::array<Biquad, 2> highpass, lowpass;
        std::array<AntialiasedTanh, 2> driveSaturation, characterSaturation;
        float lastLow = -1.0f, lastHigh = -1.0f;
        float envelope = 0.0f, gate = 0.0f;
        float presence = 0.0f, presenceRelease = 0.9997f;   // input-follower for the added noise
        float envAttackCoeff = 0.012f, envReleaseCoeff = 0.0012f;
        float gateOpenCoeff  = 0.035f, gateCloseCoeff  = 0.0035f;
        double carrierPhase = 0.0, flutterPhase = 0.0, humPhase = 0.0;
        int burstSamples = 0;
        uint32_t rngState = 0x91e10da5u;
    };
}
