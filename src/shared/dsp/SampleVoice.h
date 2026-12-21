#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "StateVariableFilter.h"
#include "Lfo.h"
#include "ModMatrix.h"
#include <array>
#include <cstdint>
#include <cmath>

namespace dishsoap::dsp
{
    // Per-trigger settings for sample playback — shared by the sampler (one
    // sample mapped across the keyboard) and the drum machine (one sample per
    // pad). Times in the env are seconds; loop points are fractions of the
    // sample length.
    //
    // Everything past the basic block defaults to a no-op (filter off, no LFO,
    // centred pan, full velocity, plain forward loop) so the drum machine — which
    // only sets the basic fields — sounds exactly as before.
    struct SampleSettings
    {
        int   rootNote      = 60;
        float tuneSemitones = 0.0f;
        float fineCents      = 0.0f;
        float gain          = 1.0f;
        float pan           = 0.0f;     // -1..1 (ignored on mono output)
        bool  reverse       = false;
        bool  loop          = false;
        bool  pingpong      = false;    // bounce instead of wrap
        bool  oneShot       = false;    // ignore note-off and play to the end
        bool  loopUntilRelease = false; // leave the loop and play the tail on note-off
        float loopXfade01   = 0.0f;     // crossfade as a fraction of the loop length
        double playStart01  = 0.0;
        double playEnd01     = 1.0;
        bool  useSeparateLoopRange = false;
        double loopStart01  = 0.0;
        double loopEnd01    = 1.0;
        juce::ADSR::Parameters env { 0.001f, 0.1f, 1.0f, 0.2f };   // amp envelope

        float velSens = 1.0f;           // 1 = velocity drives amp fully, 0 = ignore velocity

        // Filter (off by default → drum machine path unchanged).
        bool  filterOn      = false;
        int   filterType    = 0;        // 0 LP, 1 HP, 2 BP
        float filterCutoff  = 20000.0f; // Hz
        float filterReso    = 0.0f;     // 0..1
        float filterEnvAmt  = 0.0f;     // octaves of sweep at full env (signed)
        float filterKeytrack = 0.0f;    // 0..1 (1 = full keyboard tracking)
        float velToFilter   = 0.0f;     // octaves at full velocity
        juce::ADSR::Parameters filterEnv { 0.005f, 0.2f, 0.4f, 0.2f };

        // LFO.
        float lfoRate  = 5.0f;          // Hz
        float lfoDepth = 0.0f;          // 0..1 (0 = off)
        int   lfoTarget = 0;            // 0 filter, 1 pitch, 2 amp

        // Four-route matrix. LFO 1 reuses the legacy rate so existing patches
        // keep their modulation speed; the old depth/target quick route remains
        // active alongside this matrix for complete preset compatibility.
        std::array<LfoShape, 2> lfoShape { LfoShape::sine, LfoShape::triangle };
        float lfo2Rate = 0.25f;
        std::array<ModSlot, 4> modSlots {};

        // Granular playback. Disabled by default so existing Sampler states and
        // Drum Machine voices retain their exact conventional playback path.
        bool  granular = false;
        bool  grainFreeze = true;       // hold position; false scans through the play window
        float grainSizeMs = 80.0f;      // duration of each Hann-windowed grain
        float grainDensity = 18.0f;     // grains per second
        float grainPosition01 = 0.5f;   // centre inside the active play window
        float grainSpray01 = 0.1f;      // random source-position range
        float grainPitchRandom = 0.0f;  // random pitch range in semitones
        float grainStereo = 0.5f;       // random stereo balance spread
    };

    // Plays a sample buffer at a pitch with interpolation, an amp ADSR, an
    // optional resonant multimode filter (with its own ADSR / keytrack / velocity
    // / LFO), pitch bend, pan, and forward / ping-pong / crossfaded loops.
    class SampleVoice
    {
    public:
        void setOutputRate (double sr) noexcept
        {
            outputRate = sr;
            adsr.setSampleRate (sr);
            filterAdsr.setSampleRate (sr);
            filter[0].setSampleRate (sr);
            filter[1].setSampleRate (sr);
        }

        void setBend (float semis) noexcept { bendSemis = semis; }
        void setExpression (float bend, float wheel, float press, float slide) noexcept
        {
            bendSemis = bend;
            modWheel = juce::jlimit (0.0f, 1.0f, wheel);
            pressure = juce::jlimit (0.0f, 1.0f, press);
            timbre = juce::jlimit (0.0f, 1.0f, slide);
        }

        // Grain controls are safe to refresh once per host block so position,
        // density and cloud character remain responsive during a held note.
        void updateLiveSettings (const SampleSettings& next) noexcept
        {
            if (! settings.granular && next.granular)
            {
                for (auto& grain : grains) grain = {};
                grainCountdown = 0.0;
                scanPos = winStart + juce::jlimit (0.0, 1.0,
                    (double) next.grainPosition01)
                    * juce::jmax (1, winEnd - winStart - 1);
            }
            settings.granular = next.granular;
            settings.grainFreeze = next.grainFreeze;
            settings.grainSizeMs = next.grainSizeMs;
            settings.grainDensity = next.grainDensity;
            settings.grainPosition01 = next.grainPosition01;
            settings.grainSpray01 = next.grainSpray01;
            settings.grainPitchRandom = next.grainPitchRandom;
            settings.grainStereo = next.grainStereo;
            settings.lfoRate = next.lfoRate;
            settings.lfoDepth = next.lfoDepth;
            settings.lfoTarget = next.lfoTarget;
            settings.lfoShape = next.lfoShape;
            settings.lfo2Rate = next.lfo2Rate;
            settings.modSlots = next.modSlots;
        }

        void updateGranularSettings (const SampleSettings& next) noexcept
        { updateLiveSettings (next); }

        void start (const juce::AudioBuffer<float>* src, double srcRate,
                    int midiNote, float vel, const SampleSettings& s) noexcept
        {
            source = src; sourceRate = srcRate; settings = s; velocity = vel; note = midiNote;
            if (source == nullptr || source->getNumSamples() == 0) { active = false; return; }

            const double semis = (double) (midiNote - s.rootNote) + s.tuneSemitones + s.fineCents / 100.0;
            baseRatio = std::pow (2.0, semis / 12.0) * (srcRate / outputRate);

            const int len = source->getNumSamples();
            winStart = juce::jlimit (0, len - 1, (int) (s.playStart01 * len));
            winEnd   = juce::jlimit (winStart + 1, len, (int) (s.playEnd01 * len));
            loopStart = s.useSeparateLoopRange
                ? juce::jlimit (winStart, winEnd - 1, (int) (s.loopStart01 * len)) : winStart;
            loopEnd = s.useSeparateLoopRange
                ? juce::jlimit (loopStart + 1, winEnd, (int) (s.loopEnd01 * len)) : winEnd;
            curDir   = s.reverse ? -1 : 1;
            pos = s.reverse ? (double) (winEnd - 1) : (double) winStart;

            adsr.setParameters (s.env);             adsr.reset();       adsr.noteOn();
            filterAdsr.setParameters (s.filterEnv); filterAdsr.reset(); filterAdsr.noteOn();
            filter[0].reset(); filter[1].reset();
            lfoPhase = {}; bendSemis = 0.0f;
            modWheel = pressure = timbre = 0.0f;
            for (auto& grain : grains) grain = {};
            grainCountdown = 0.0;
            scanPos = winStart + juce::jlimit (0.0, 1.0, (double) s.grainPosition01)
                                * juce::jmax (1, winEnd - winStart - 1);
            randomState = 0x9e3779b9u ^ (std::uint32_t) midiNote * 0x45d9f3bu
                        ^ (std::uint32_t) len ^ (++triggerSerial * 0x27d4eb2du);
            active = true;
        }

        void stop (bool allowTailOff) noexcept
        {
            if (allowTailOff && settings.loopUntilRelease && ! settings.granular)
            {
                settings.loop = false;
                return;
            }
            if (settings.oneShot && allowTailOff && ! settings.loop) return;
            adsr.noteOff(); filterAdsr.noteOff();
            if (! allowTailOff) active = false;
        }

        bool isActive() const noexcept { return active; }

        void renderAdd (juce::AudioBuffer<float>& out, int start, int num) noexcept
        {
            if (! active || source == nullptr) return;

            const int srcLen = source->getNumSamples();
            const int srcCh  = source->getNumChannels();
            const int outCh  = out.getNumChannels();
            const auto& S = settings;
            const int loopLen = juce::jmax (1, loopEnd - loopStart);
            const double xfade = (S.loop && ! S.pingpong) ? (double) S.loopXfade01 * loopLen : 0.0;
            const std::array<double, 2> lfoInc {
                (double) S.lfoRate / outputRate, (double) S.lfo2Rate / outputRate };
            const bool matrixActive = activeModRoutes (S.modSlots) > 0;

            // Equal-power pan (stereo output only).
            const float panAng = (S.pan * 0.5f + 0.5f) * 1.5707963f;
            const float panL = outCh > 1 ? std::cos (panAng) : 1.0f;
            const float panR = outCh > 1 ? std::sin (panAng) : 1.0f;
            const float velAmp = 1.0f - S.velSens + S.velSens * velocity;

            // 4-point Catmull-Rom read: transposed playback (any pitch != 1.0)
            // through linear interpolation dulls highs and adds imaging — cubic
            // keeps pitched-up hats crisp and pitched-down bass clean.
            auto readAt = [&] (int sc, double p) noexcept
            {
                const int    i  = (int) std::floor (p);
                const float  t  = (float) (p - std::floor (p));
                auto at = [&] (int idx) noexcept
                    { return source->getSample (sc, juce::jlimit (0, srcLen - 1, idx)); };
                const float ym1 = at (i - 1), y0 = at (i), y1 = at (i + 1), y2 = at (i + 2);

                const float c1 = 0.5f * (y1 - ym1);
                const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
                const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                return ((c3 * t + c2) * t + c1) * t + y0;
            };

            auto random01 = [this]() noexcept
            {
                randomState ^= randomState << 13;
                randomState ^= randomState >> 17;
                randomState ^= randomState << 5;
                return (float) (randomState & 0x00ffffffu) / 16777215.0f;
            };
            auto wrapToPlayWindow = [&] (double p) noexcept
            {
                const double length = (double) juce::jmax (1, winEnd - winStart);
                p = std::fmod (p - winStart, length);
                if (p < 0.0) p += length;
                return p + winStart;
            };
            const double grainInterval = outputRate
                / juce::jlimit (1.0f, 80.0f, S.grainDensity);
            const int grainLength = juce::jlimit (
                16, (int) (outputRate * 0.4),
                juce::roundToInt (outputRate * juce::jlimit (
                    5.0f, 400.0f, S.grainSizeMs) / 1000.0));
            const float grainOverlap = juce::jmax (
                1.0f, S.grainDensity * (float) grainLength / (float) outputRate);
            const float grainNormalise = juce::jmin (1.0f, 2.0f / grainOverlap);

            auto spawnGrain = [&] (double ratio, float positionOffset) noexcept
            {
                Grain* target = nullptr;
                for (auto& grain : grains)
                    if (! grain.active) { target = &grain; break; }
                if (target == nullptr)
                {
                    target = &grains[0];
                    for (auto& grain : grains)
                        if (grain.age > target->age) target = &grain;
                }

                const double windowLength = (double) juce::jmax (1, winEnd - winStart);
                const double fixedCentre = winStart
                    + juce::jlimit (0.0, 1.0,
                        (double) S.grainPosition01 + (double) positionOffset)
                    * juce::jmax (1.0, windowLength - 1.0);
                const double centre = S.grainFreeze ? fixedCentre : scanPos;
                const double spray = ((double) random01() * 2.0 - 1.0)
                    * juce::jlimit (0.0f, 1.0f, S.grainSpray01) * windowLength * 0.5;
                const double randomSemis = ((double) random01() * 2.0 - 1.0)
                    * juce::jlimit (0.0f, 24.0f, S.grainPitchRandom);
                const double step = ratio * std::pow (2.0, randomSemis / 12.0)
                    * (S.reverse ? -1.0 : 1.0);

                target->active = true;
                target->length = grainLength;
                target->age = 0;
                target->step = step;
                target->position = wrapToPlayWindow (
                    centre - step * (double) grainLength * 0.5 + spray);
                const float pan = ((float) random01() * 2.0f - 1.0f)
                    * juce::jlimit (0.0f, 1.0f, S.grainStereo);
                target->left = pan <= 0.0f ? 1.0f : 1.0f - pan;
                target->right = pan >= 0.0f ? 1.0f : 1.0f + pan;
                target->windowSin = 0.0;
                target->windowCos = 1.0;
                const double windowDelta = 6.28318530717958648
                    / (double) juce::jmax (1, grainLength - 1);
                target->windowDeltaSin = std::sin (windowDelta);
                target->windowDeltaCos = std::cos (windowDelta);
            };

            for (int n = start; n < start + num; ++n)
            {
                if (! adsr.isActive()) { active = false; break; }

                if (! S.loop && ! S.granular)
                {
                    if (curDir > 0 && pos >= winEnd)   { active = false; break; }
                    if (curDir < 0 && pos <  winStart) { active = false; break; }
                }

                const float ampEnv  = adsr.getNextSample();
                const float filtEnv = filterAdsr.getNextSample();
                const float lfo = S.lfoDepth > 0.0f
                    ? dsp::lfoValueBipolar (S.lfoShape[0], lfoPhase[0]) : 0.0f;
                float matrixLfo1 = 0.0f, matrixLfo2 = 0.0f;
                if (matrixActive)
                {
                    matrixLfo1 = dsp::lfoValueBipolar (S.lfoShape[0], lfoPhase[0]);
                    matrixLfo2 = dsp::lfoValueBipolar (S.lfoShape[1], lfoPhase[1]);
                }
                lfoPhase[0] += lfoInc[0];
                lfoPhase[1] += lfoInc[1];
                for (auto& phase : lfoPhase)
                    if (phase >= 1.0e7) phase -= 1.0e7;
                const auto mod = evaluateModMatrix (
                    S.modSlots, matrixLfo1, matrixLfo2, filtEnv, ampEnv, velocity,
                    modWheel, pressure, timbre);
                float modPanL = panL, modPanR = panR;
                if (outCh > 1 && std::abs (mod.timbre) > 1.0e-7f)
                {
                    const float modPan = juce::jlimit (-1.0f, 1.0f, S.pan + mod.timbre);
                    const float angle = (modPan * 0.5f + 0.5f) * 1.5707963f;
                    modPanL = std::cos (angle);
                    modPanR = std::sin (angle);
                }

                // Pitch: bend + (LFO if targeting pitch).
                double pitchOct = bendSemis / 12.0;
                if (S.lfoTarget == 1) pitchOct += (double) lfo * S.lfoDepth * (2.0 / 12.0);
                pitchOct += (double) mod.pitchSemitones / 12.0;
                const double ratio = baseRatio * std::pow (2.0, pitchOct);

                if (S.granular && grainCountdown <= 0.0)
                {
                    spawnGrain (ratio, mod.position);
                    grainCountdown += grainInterval;
                }

                // Filter cutoff modulation (octaves).
                if (S.filterOn)
                {
                    float oct = S.filterEnvAmt * filtEnv
                              + S.filterKeytrack * (float) (note - 60) / 12.0f
                              + S.velToFilter * velocity;
                    if (S.lfoTarget == 0) oct += lfo * S.lfoDepth * 2.0f;
                    oct += mod.cutoffOctaves;
                    const float cut = juce::jlimit (20.0f, (float) (outputRate * 0.49),
                                                    S.filterCutoff * std::pow (2.0f, oct));
                    const float resonance = juce::jlimit (
                        0.0f, 1.0f, S.filterReso + mod.resonance);
                    filter[0].setParams (cut, resonance);
                    filter[1].setParams (cut, resonance);
                }

                // Amp LFO (tremolo).
                const float ampLfo = S.lfoTarget == 2 ? 1.0f - S.lfoDepth * 0.5f * (0.5f - 0.5f * lfo) : 1.0f;
                const float modLevel = juce::jlimit (0.0f, 2.0f, 1.0f + mod.level);

                for (int ch = 0; ch < outCh; ++ch)
                {
                    const int sc = juce::jmin (ch, srcCh - 1);
                    float s = 0.0f;
                    if (S.granular)
                    {
                        for (const auto& grain : grains)
                            if (grain.active)
                            {
                                const float window = (float) (0.5 - 0.5 * grain.windowCos);
                                s += readAt (sc, grain.position) * window
                                   * (ch == 0 ? grain.left : grain.right) * grainNormalise;
                            }
                    }
                    else
                        s = readAt (sc, pos);

                    // Loop crossfade (forward loops only) to hide the seam.
                    if (! S.granular && xfade > 0.0 && curDir > 0 && pos > loopEnd - xfade)
                    {
                        const float t = (float) ((loopEnd - pos) / xfade);         // 1 → 0
                        s = s * t + readAt (sc, pos - loopLen) * (1.0f - t);
                    }

                    if (S.filterOn) s = filter[ch < 2 ? ch : 0].process (s, S.filterType);

                    const float panG = ch == 0 ? modPanL : modPanR;
                    out.addSample (ch, n, s * ampEnv * ampLfo * modLevel
                                           * velAmp * S.gain * panG);
                }

                if (S.granular)
                {
                    grainCountdown -= 1.0;
                    for (auto& grain : grains)
                        if (grain.active)
                        {
                            grain.position += grain.step;
                            if (grain.position < winStart || grain.position >= winEnd)
                                grain.position = wrapToPlayWindow (grain.position);
                            const double nextCos = grain.windowCos * grain.windowDeltaCos
                                                 - grain.windowSin * grain.windowDeltaSin;
                            grain.windowSin = grain.windowSin * grain.windowDeltaCos
                                            + grain.windowCos * grain.windowDeltaSin;
                            grain.windowCos = nextCos;
                            if (++grain.age >= grain.length) grain.active = false;
                        }
                    if (! S.grainFreeze)
                        scanPos = wrapToPlayWindow (scanPos + (double) curDir * ratio);
                }
                else
                    pos += (double) curDir * ratio;

                // Loop handling.
                if (S.loop && ! S.granular)
                {
                    if (S.pingpong)
                    {
                        if (pos >= loopEnd)   { pos = 2.0 * loopEnd - pos;   curDir = -1; }
                        if (pos <= loopStart) { pos = 2.0 * loopStart - pos; curDir = 1; }
                    }
                    else if (curDir > 0 && pos >= loopEnd) pos -= loopLen;
                    else if (curDir < 0 && pos <  loopStart) pos += loopLen;
                }
            }
        }

    private:
        struct Grain
        {
            double position = 0.0, step = 1.0;
            double windowSin = 0.0, windowCos = 1.0;
            double windowDeltaSin = 0.0, windowDeltaCos = 1.0;
            int age = 0, length = 0;
            float left = 1.0f, right = 1.0f;
            bool active = false;
        };

        const juce::AudioBuffer<float>* source = nullptr;
        double sourceRate = 44100.0, outputRate = 44100.0, pos = 0.0, baseRatio = 1.0;
        std::array<double, 2> lfoPhase {};
        double scanPos = 0.0, grainCountdown = 0.0;
        int winStart = 0, winEnd = 0, loopStart = 0, loopEnd = 0, curDir = 1, note = 60;
        float velocity = 1.0f, bendSemis = 0.0f;
        float modWheel = 0.0f, pressure = 0.0f, timbre = 0.0f;
        bool active = false;
        std::array<Grain, 32> grains {};
        std::uint32_t randomState = 1, triggerSerial = 0;
        juce::ADSR adsr, filterAdsr;
        StateVariableFilter filter[2];
        SampleSettings settings;
    };
}
