#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace dishsoap::dsp
{
    // The glitch effects. Each one is a lane of a step pattern; several can be
    // on in the same step and they stack.
    namespace glitch
    {
        enum Lane : int
        {
            stutter = 0, reverse, scatter, tapeStop, gate, chaos,
            repitch, crush, filter, freeze, shuffle,
            numLanes
        };

        inline constexpr int maxSteps = 16;
        inline constexpr uint32_t bit (int lane) noexcept { return 1u << (unsigned) lane; }

        // These replace what is heard with audio read back from the recent
        // past. The others (gate, crush, filter) colour whatever is playing.
        inline constexpr uint32_t replayLanes = bit (stutter) | bit (reverse) | bit (scatter)
                                              | bit (tapeStop) | bit (repitch) | bit (freeze)
                                              | bit (shuffle);
    }

    struct GlitchSettings
    {
        // The pattern: bit s of steps[lane] turns that effect on for step s.
        // Neighbouring steps of one lane are one longer event, not separate ones.
        std::array<uint16_t, glitch::numLanes> steps {};
        std::array<float, glitch::numLanes> chance { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
        int length = glitch::maxSteps;
        bool random = false;        // roll the pattern instead of reading it
        float amount = 0.3f;        // how busy the rolled pattern is
        uint32_t held = 0;          // lanes held on by hand, whatever the pattern says

        int   stutterRepeats = 4;       // per step
        float stutterSlide = 0.0f;      // -1..1: octaves the repeats slide by the end
        float stutterFade = 0.2f;       // 0..1: how much quieter the last repeat is

        float reverseSteps = 1.0f;      // length of each reversed chunk, in steps
        float reverseFade = 0.3f;       // 0..1: swell into each chunk

        float scatterReach = 0.6f;      // 0..1: how far back slices come from
        int   scatterSlices = 2;        // per step
        float scatterBackwards = 0.35f; // 0..1: chance a slice plays backwards

        float tapeTime = 1.0f;          // 0.1..1: share of the event spent stopping
        float tapeSpin = 0.0f;          // 0..1: spin back up at the end

        int   gateChops = 2;            // per step
        float gateWidth = 0.5f;         // 0.1..0.9: open share of each chop
        float gateSoft = 0.1f;          // 0..1: edge softness

        float chaosWild = 0.6f;         // 0..1: how many effects a chaos step picks

        float pitchSemitones = 12.0f;   // -24..24
        float pitchGlide = 0.0f;        // 0..1: share of the event spent getting there

        float crushBits = 6.0f;         // 2..16
        float crushRate = 0.3f;         // 0..1: sample-rate reduction

        float filterDirection = -1.0f;  // -1 closes, +1 opens; size is the depth
        float filterReso = 0.4f;        // 0..1

        float freezeMs = 20.0f;         // grain length
        float freezeDrift = 0.0f;       // -1..1: octaves the grain drifts

        int   shuffleSlices = 4;        // per step
        int   shuffleOrder = 3;         // which reordering, 1..8
    };

    struct GlitchFrame
    {
        float left = 0.0f, right = 0.0f;
        uint32_t active = 0;            // lanes sounding now
    };

    // Keeps the last few seconds of input and, step by step, replaces or
    // colours the signal. Timing comes from the caller as a step number
    // (`tick`) and how far through that step we are, so the same place in a
    // song always gets the same edits: every "random" choice is a hash of the
    // step number, not a running generator. prepare() owns every allocation;
    // process() is fixed work and allocation-free.
    class GlitchEngine
    {
    public:
        void prepare (double newSampleRate, double bufferSeconds = 8.0)
        {
            sampleRate = std::max (1.0, newSampleRate);
            capacity = std::max<int64_t> (4096, (int64_t) std::ceil (sampleRate * bufferSeconds));
            ringL.assign ((size_t) capacity, 0.0f);
            ringR.assign ((size_t) capacity, 0.0f);
            fadeSamples = std::max (16, (int) std::lround (0.002 * sampleRate));
            reset();
        }

        void reset() noexcept
        {
            std::fill (ringL.begin(), ringL.end(), 0.0f);
            std::fill (ringR.begin(), ringR.end(), 0.0f);
            now = 0;
            started = false;
            lastTick = 0;
            lastHeld = 0;
            heldCounter = 0;
            activeMask = replayMask = 0;
            for (auto& l : lanes) l = {};
            heldStart.fill (0.0);
            heldId.fill (0);
            stepStart = 0.0;
            stepLength = 4800.0;
            head = {};
            outgoing = {};
            fadeLeft = 0;
            fadeTotal = 1;
            nextAnchor = std::numeric_limits<double>::max();
            sliceSpeed = 1.0;
            sliceGain = 1.0f;
            sliceSwells = false;
            forceAnchor = false;
            crushAmount = filterAmount = gateAmount = 0.0f;
            crushCount = 0;
            crushHeldL = crushHeldR = 0.0f;
            crushLevels = 32.0f;
            crushBitsSeen = -1.0f;
            filterCount = 0;
            filterA1 = filterA2 = filterA3 = 0.0f;
            filterState = {};
            filterPhase = 0.0;
            gateLevel = 1.0f;
        }

        GlitchFrame process (float inputL, float inputR, const GlitchSettings& s,
                             int64_t tick, double stepSamples, double phaseInStep) noexcept
        {
            GlitchFrame frame { inputL, inputR, 0 };
            if (ringL.empty())
                return frame;

            // Record first, so "now" is always readable.
            const auto index = (size_t) (now % capacity);
            ringL[index] = inputL;
            ringR[index] = inputR;

            const bool newStep = ! started || tick != lastTick;
            if (newStep)
            {
                stepLength = std::max (16.0, stepSamples);
                stepStart = (double) now - std::clamp (phaseInStep, 0.0, 1.0) * stepLength;
            }
            if (newStep || s.held != lastHeld)
                plan (s, tick);
            started = true;

            // What is heard: the live sound, or a piece of the recent past. A
            // change from one to another is a short crossfade, not a cut.
            if (replayMask != 0 && (forceAnchor || (double) now >= nextAnchor))
                anchor (s, tick);
            float wetL = inputL, wetR = inputR;
            if (! head.live)
                readCurrent (s, wetL, wetR);
            if (fadeLeft > 0)
            {
                float oldL = inputL, oldR = inputR;
                if (! outgoing.live)
                    readHead (outgoing, oldL, oldR);
                const float keep = (float) fadeLeft / (float) fadeTotal;
                wetL += (oldL - wetL) * keep;
                wetR += (oldR - wetR) * keep;
                --fadeLeft;
            }

            // The colouring effects fade in and out over the same short time.
            const float ramp = 1.0f / (float) fadeSamples;
            colour (crushAmount, (activeMask & glitch::bit (glitch::crush)) != 0, ramp, wetL, wetR,
                    [this, &s] (float& l, float& r) { applyCrush (s, l, r); });
            colour (filterAmount, (activeMask & glitch::bit (glitch::filter)) != 0, ramp, wetL, wetR,
                    [this, &s] (float& l, float& r) { applyFilter (s, l, r); });
            colour (gateAmount, (activeMask & glitch::bit (glitch::gate)) != 0, ramp, wetL, wetR,
                    [this, &s] (float& l, float& r) { applyGate (s, l, r); });

            wetL = std::clamp (wetL, -4.0f, 4.0f);
            wetR = std::clamp (wetR, -4.0f, 4.0f);

            ++now;
            frame.left = wetL;
            frame.right = wetR;
            frame.active = activeMask;
            return frame;
        }

        // Which lanes the pattern (or the roll) turns on at a step, before
        // anything is held by hand. The editor uses this to light the grid.
        static uint32_t lanesAt (const GlitchSettings& s, int64_t tick) noexcept
        {
            uint32_t mask = 0;
            std::array<Event, glitch::numLanes> events;
            planEvents (s, tick, events);
            for (int lane = 0; lane < glitch::numLanes; ++lane)
                if (events[(size_t) lane].on)
                    mask |= glitch::bit (lane);
            return mask;
        }

        // The slice order Shuffle plays for a given setting: never the
        // original order.
        static int shuffledSlice (int slices, int order, int position) noexcept
        {
            slices = std::clamp (slices, 1, 16);
            std::array<int, 16> index {};
            for (int i = 0; i < slices; ++i) index[(size_t) i] = i;
            for (int i = slices - 1; i > 0; --i)
            {
                const int other = (int) (hash (order, slices, (uint32_t) i) % (uint32_t) (i + 1));
                std::swap (index[(size_t) i], index[(size_t) other]);
            }
            bool unchanged = true;
            for (int i = 0; i < slices; ++i) unchanged = unchanged && index[(size_t) i] == i;
            position = std::clamp (position, 0, slices - 1);
            return unchanged ? (position + 1) % slices : index[(size_t) position];
        }

    private:
        struct Event
        {
            bool on = false;
            int64_t startTick = 0;
            int steps = 1;
        };

        struct LaneState
        {
            bool on = false;
            int64_t id = 0;         // which event this is
            double start = 0.0;     // in samples
            double length = 0.0;    // in samples
        };

        // A place in the recorded audio being played back: a slice, where in
        // it we are, and how it is read.
        struct Head
        {
            bool live = true;       // not reading the past at all
            double base = 0.0, length = 0.0, cursor = 0.0, speed = 1.0;
            float gain = 1.0f;
            bool reverse = false, loops = false;
        };

        static float clamp01 (float x) noexcept { return std::clamp (x, 0.0f, 1.0f); }

        template <typename Effect>
        static void colour (float& amount, bool on, float ramp, float& left, float& right,
                            Effect&& effect) noexcept
        {
            amount = on ? std::min (1.0f, amount + ramp) : std::max (0.0f, amount - ramp);
            if (amount <= 0.0f)
                return;
            float l = left, r = right;
            effect (l, r);
            left += (l - left) * amount;
            right += (r - right) * amount;
        }

        // Start a crossfade from whatever was playing to whatever plays next.
        void beginFade (const Head& from, double newSliceLength) noexcept
        {
            outgoing = from;
            fadeTotal = std::max (8, std::min (fadeSamples, (int) (newSliceLength * 0.25)));
            fadeLeft = fadeTotal;
        }

        static uint32_t hash (int64_t a, int b, uint32_t c) noexcept
        {
            constexpr uint64_t k1 = 0x9E3779B97F4A7C15u, k2 = 0xBF58476D1CE4E5B9u, k3 = 0x94D049BB133111EBu;
            uint64_t x = (uint64_t) a * k1 + (uint64_t) (b + 1) * k2 + (uint64_t) (c + 1) * k3;
            x ^= x >> 30; x *= k2;
            x ^= x >> 27; x *= k3;
            x ^= x >> 31;
            return (uint32_t) (x >> 32);
        }
        static float unit (uint32_t h) noexcept { return (float) (h >> 8) / 16777216.0f; }

        static Event patternEvent (const GlitchSettings& s, int lane, int64_t tick) noexcept
        {
            const int length = std::clamp (s.length, 1, glitch::maxSteps);
            int64_t step = tick % length;
            if (step < 0) step += length;
            const int64_t cycle = tick - step;
            const uint32_t bits = (uint32_t) s.steps[(size_t) lane] & ((1u << (unsigned) length) - 1u);
            if (((bits >> (unsigned) step) & 1u) == 0)
                return {};
            int first = (int) step, last = (int) step;
            while (first > 0 && ((bits >> (unsigned) (first - 1)) & 1u) != 0) --first;
            while (last + 1 < length && ((bits >> (unsigned) (last + 1)) & 1u) != 0) ++last;
            // One roll for the whole event, so it plays in full or not at all.
            if (unit (hash (cycle + first, lane, 11)) >= s.chance[(size_t) lane])
                return {};
            return { true, cycle + first, last - first + 1 };
        }

        static Event randomEvent (const GlitchSettings& s, int lane, int64_t tick) noexcept
        {
            const float probability = clamp01 (s.amount) * clamp01 (s.chance[(size_t) lane]) * 0.25f;
            for (int back = 3; back >= 0; --back)
            {
                const int64_t t = tick - back;
                if (unit (hash (t, lane, 21)) >= probability)
                    continue;
                const uint32_t roll = hash (t, lane, 22) % 20u;
                const int steps = roll < 10 ? 1 : roll < 15 ? 2 : roll < 18 ? 3 : 4;
                if (steps > back)
                    return { true, t, steps };
            }
            return {};
        }

        static void planEvents (const GlitchSettings& s, int64_t tick,
                                std::array<Event, glitch::numLanes>& events) noexcept
        {
            for (int lane = 0; lane < glitch::numLanes; ++lane)
                events[(size_t) lane] = s.random ? randomEvent (s, lane, tick)
                                                 : patternEvent (s, lane, tick);

            // A chaos step switches on one to three of the other effects, with
            // their own settings, for that step.
            if (events[glitch::chaos].on)
            {
                const float wild = clamp01 (s.chaosWild);
                const int picks = 1 + (unit (hash (tick, glitch::chaos, 31)) < wild ? 1 : 0)
                                    + (unit (hash (tick, glitch::chaos, 32)) < wild * 0.6f ? 1 : 0);
                for (int i = 0; i < picks; ++i)
                {
                    int lane = (int) (hash (tick, glitch::chaos, 40u + (uint32_t) i)
                                      % (uint32_t) (glitch::numLanes - 1));
                    if (lane >= glitch::chaos) ++lane;
                    if (! events[(size_t) lane].on)
                        events[(size_t) lane] = { true, tick, 1 };
                }
            }
        }

        void plan (const GlitchSettings& s, int64_t tick) noexcept
        {
            // A lane pressed by hand starts now, wherever in the step we are.
            for (int lane = 0; lane < glitch::numLanes; ++lane)
            {
                const uint32_t b = glitch::bit (lane);
                if ((s.held & b) != 0 && (lastHeld & b) == 0)
                {
                    heldStart[(size_t) lane] = (double) now;
                    heldId[(size_t) lane] = std::numeric_limits<int64_t>::min() + (++heldCounter);
                }
            }

            std::array<Event, glitch::numLanes> events;
            planEvents (s, tick, events);

            const uint32_t replayBefore = replayMask;
            uint32_t mask = 0;
            bool replayChanged = false;
            for (int lane = 0; lane < glitch::numLanes; ++lane)
            {
                LaneState next;
                const uint32_t b = glitch::bit (lane);
                if ((s.held & b) != 0)
                {
                    next.on = true;
                    next.id = heldId[(size_t) lane];
                    next.start = heldStart[(size_t) lane];
                    next.length = 4.0 * stepLength;   // a held effect behaves like a four-step event
                }
                else if (events[(size_t) lane].on)
                {
                    const auto& e = events[(size_t) lane];
                    next.on = true;
                    next.id = e.startTick;
                    next.start = stepStart - (double) (tick - e.startTick) * stepLength;
                    next.length = (double) e.steps * stepLength;
                }

                auto& state = lanes[(size_t) lane];
                const bool fresh = next.on && (! state.on || state.id != next.id);
                state = next;
                if (next.on) mask |= b;
                if (fresh)
                {
                    if ((glitch::replayLanes & b) != 0) replayChanged = true;
                    if (lane == glitch::filter) { filterCount = 0; if (filterAmount <= 0.0f) filterState = {}; }
                    if (lane == glitch::crush)  crushCount = 0;
                    if (lane == glitch::gate && gateAmount <= 0.0f) gateLevel = 1.0f;
                }
            }

            activeMask = mask;
            replayMask = mask & glitch::replayLanes;
            if (replayMask != replayBefore || replayChanged)
                forceAnchor = replayMask != 0;
            if (replayMask == 0 && ! head.live)
            {
                // Back to the live sound.
                beginFade (head, (double) fadeSamples * 4.0);
                head = {};
                forceAnchor = false;
            }
            lastTick = tick;
            lastHeld = s.held;
        }

        double pitchRatioAtMost (const GlitchSettings& s) const noexcept
        {
            if (! lanes[glitch::repitch].on)
                return 1.0;
            return std::max (1.0, std::exp2 ((double) std::clamp (s.pitchSemitones, -24.0f, 24.0f) / 12.0));
        }

        // Chooses the piece of recent audio to play next.
        void anchor (const GlitchSettings& s, int64_t tick) noexcept
        {
            const double T = (double) now;
            const bool reversed = lanes[glitch::reverse].on;
            const double fastest = pitchRatioAtMost (s);
            const Head before = head;
            double sliceBase = 0.0, sliceLength = 16.0, cursor = 0.0;
            bool sliceReverse = reversed, sliceLoops = true;
            sliceSwells = false;
            sliceSpeed = 1.0;
            sliceGain = 1.0f;
            nextAnchor = std::numeric_limits<double>::max();

            if (lanes[glitch::freeze].on)
            {
                // One tiny grain, looped as a tone. Like stutter, it is the
                // sound at the start of the event where that can be played
                // as it arrives, and the sound just before it otherwise.
                sliceLength = std::clamp ((double) s.freezeMs * 0.001 * sampleRate, 16.0, sampleRate * 0.25);
                const bool fromPast = reversed || fastest > 1.0;
                sliceBase = lanes[glitch::freeze].start - (fromPast ? sliceLength : 0.0);
            }
            else if (lanes[glitch::stutter].on)
            {
                const auto& e = lanes[glitch::stutter];
                sliceLength = std::max (16.0, stepLength / (double) std::clamp (s.stutterRepeats, 1, 64));
                const int repeat = std::max (0, (int) std::floor ((T - e.start) / sliceLength + 1.0e-6));
                const int total = std::max (1, (int) std::lround (e.length / sliceLength));
                const float along = total > 1 ? std::min (1.0f, (float) repeat / (float) (total - 1)) : 0.0f;
                sliceSpeed = std::exp2 ((double) (std::clamp (s.stutterSlide, -1.0f, 1.0f) * along));
                sliceGain = 1.0f - clamp01 (s.stutterFade) * along;
                // The first pass is the live sound at the step, so the repeats
                // are of what is playing there. That only works when the first
                // pass runs forwards at normal speed or slower.
                const bool firstPassFromPast = repeat == 0 && (reversed || fastest > 1.0);
                sliceBase = e.start - (firstPassFromPast ? sliceLength : 0.0);
                nextAnchor = e.start + (double) (repeat + 1) * sliceLength;
            }
            else if (lanes[glitch::shuffle].on)
            {
                const int slices = std::clamp (s.shuffleSlices, 1, 16);
                sliceLength = std::max (16.0, stepLength / (double) slices);
                const int position = std::clamp ((int) std::floor ((T - stepStart) / sliceLength + 1.0e-6),
                                                 0, slices - 1);
                sliceBase = stepStart - stepLength
                          + (double) shuffledSlice (slices, s.shuffleOrder, position) * sliceLength;
                nextAnchor = stepStart + (double) (position + 1) * sliceLength;
            }
            else if (lanes[glitch::scatter].on)
            {
                const int slices = std::clamp (s.scatterSlices, 1, 16);
                sliceLength = std::max (16.0, stepLength / (double) slices);
                const int position = std::clamp ((int) std::floor ((T - stepStart) / sliceLength + 1.0e-6),
                                                 0, slices - 1);
                const double sliceStart = stepStart + (double) position * sliceLength;
                const int reach = std::max (1, (int) std::lround (clamp01 (s.scatterReach) * 32.0f));
                const int available = (int) std::floor (((double) filled() - 16.0 - (T - sliceStart))
                                                        / sliceLength);
                const int furthest = std::max (1, std::min (reach, available));
                const int back = 1 + (int) (hash (tick, glitch::scatter, 50u + (uint32_t) position)
                                            % (uint32_t) furthest);
                sliceBase = sliceStart - (double) back * sliceLength;
                if (unit (hash (tick, glitch::scatter, 70u + (uint32_t) position)) < clamp01 (s.scatterBackwards))
                    sliceReverse = ! sliceReverse;
                nextAnchor = sliceStart + sliceLength;
            }
            else if (reversed)
            {
                // Each chunk plays the audio that led up to it, backwards.
                const auto& e = lanes[glitch::reverse];
                sliceLength = std::max (16.0, (double) std::clamp (s.reverseSteps, 0.125f, 8.0f) * stepLength);
                const double chunk = std::max (0.0, std::floor ((T - e.start) / sliceLength + 1.0e-6));
                const double chunkStart = e.start + chunk * sliceLength;
                sliceBase = chunkStart - sliceLength;
                cursor = std::max (0.0, T - chunkStart);
                sliceSwells = s.reverseFade > 0.001f;
                nextAnchor = chunkStart + sliceLength;
            }
            else
            {
                // Tape stop and repitch play on from the live sound. Faster
                // than normal needs a head start, so it begins far enough back
                // to finish level with the live sound, never ahead of it.
                const bool tape = lanes[glitch::tapeStop].on;
                const double end = tape ? lanes[glitch::tapeStop].start + lanes[glitch::tapeStop].length
                                        : stepStart + stepLength;
                const double remaining = std::max (16.0, end - T);
                sliceBase = T - (fastest - 1.0) * remaining;
                sliceLength = remaining * fastest + 16.0;
                sliceLoops = false;
                if (! tape)
                    nextAnchor = end;
            }

            head.live = false;
            head.base = std::max (sliceBase, T - (double) filled() + 4.0);
            head.length = sliceLength;
            head.cursor = cursor;
            head.reverse = sliceReverse;
            head.loops = sliceLoops;
            head.speed = sliceSpeed;
            head.gain = sliceGain;
            forceAnchor = false;
            beginFade (before, sliceLength);
        }

        double lanePhase (int lane) const noexcept
        {
            const auto& l = lanes[(size_t) lane];
            return l.length > 0.0 ? std::clamp (((double) now - l.start) / l.length, 0.0, 1.0) : 0.0;
        }

        void readCurrent (const GlitchSettings& s, float& left, float& right) noexcept
        {
            double speed = sliceSpeed;
            float gain = sliceGain;

            if (lanes[glitch::repitch].on)
            {
                const float glide = clamp01 (s.pitchGlide);
                const double reached = glide > 0.001f
                    ? std::min (1.0, lanePhase (glitch::repitch) / (double) glide) : 1.0;
                speed *= std::exp2 ((double) std::clamp (s.pitchSemitones, -24.0f, 24.0f) / 12.0 * reached);
            }
            if (lanes[glitch::freeze].on && std::abs (s.freezeDrift) > 0.001f)
                speed *= std::exp2 ((double) std::clamp (s.freezeDrift, -1.0f, 1.0f) * lanePhase (glitch::freeze));
            if (lanes[glitch::tapeStop].on)
            {
                // Slows to a halt over the first part of the event, then (with
                // Spin back) speeds up again over the last part.
                const double phase = lanePhase (glitch::tapeStop);
                const double spin = 0.5 * (double) clamp01 (s.tapeSpin);
                double tape;
                if (spin > 0.0 && phase > 1.0 - spin)
                {
                    const double x = (phase - (1.0 - spin)) / spin;
                    tape = x * x;
                }
                else
                {
                    const double stopBy = std::max (0.02, (double) std::clamp (s.tapeTime, 0.1f, 1.0f) * (1.0 - spin));
                    const double x = std::max (0.0, 1.0 - phase / stopBy);
                    tape = x * x;
                }
                speed *= tape;
                gain *= (float) std::min (1.0, tape * 12.0);   // a stopped tape is silent, not a stuck sample
            }

            // Looping back to the start of the slice is a jump too: the old
            // read carries on past the end while the new one fades in.
            if (head.loops && head.cursor >= head.length)
            {
                Head past = head;
                past.loops = false;
                head.cursor = std::fmod (head.cursor, head.length);
                beginFade (past, head.length);
            }

            if (sliceSwells)
                gain *= (float) std::pow (std::clamp (head.cursor / head.length, 0.0, 1.0),
                                          2.0 * (double) clamp01 (s.reverseFade));
            head.speed = speed;
            head.gain = gain;
            readHead (head, left, right);
        }

        // Reads one sample from a head and moves it on.
        void readHead (Head& h, float& left, float& right) const noexcept
        {
            double position = h.base + (h.reverse ? h.length - 1.0 - h.cursor : h.cursor);
            position = std::clamp (position, (double) now - (double) filled() + 2.0, (double) now);
            left = readAt (ringL, position) * h.gain;
            right = readAt (ringR, position) * h.gain;
            h.cursor += h.speed;
        }

        void applyCrush (const GlitchSettings& s, float& left, float& right) noexcept
        {
            const float bits = std::clamp (s.crushBits, 2.0f, 16.0f);
            if (std::abs (bits - crushBitsSeen) > 1.0e-6f)
            {
                crushBitsSeen = bits;
                crushLevels = std::exp2 (bits - 1.0f);
            }
            if (--crushCount <= 0)
            {
                const float rate = clamp01 (s.crushRate);
                crushCount = 1 + (int) std::lround ((double) (rate * rate) * 40.0 * sampleRate / 44100.0);
                crushHeldL = std::round (left * crushLevels) / crushLevels;
                crushHeldR = std::round (right * crushLevels) / crushLevels;
            }
            left = crushHeldL;
            right = crushHeldR;
        }

        void applyFilter (const GlitchSettings& s, float& left, float& right) noexcept
        {
            if (--filterCount <= 0)
            {
                filterCount = 16;
                // A low-pass that closes (direction below zero) or opens
                // (above) across the event; the size of the value is how far.
                const double direction = std::clamp ((double) s.filterDirection, -1.0, 1.0);
                const double top = std::min (18000.0, sampleRate * 0.45);
                const double bottom = top * std::pow (200.0 / top, std::abs (direction));
                // While the effect fades out after its event, the cutoff stays
                // where the sweep ended instead of springing back.
                if (lanes[glitch::filter].on)
                    filterPhase = lanePhase (glitch::filter);
                const double phase = filterPhase;
                const double cutoff = direction < 0.0 ? top * std::pow (bottom / top, phase)
                                                      : bottom * std::pow (top / bottom, phase);
                const double g = std::tan (3.14159265358979323846 * std::clamp (cutoff, 20.0, top) / sampleRate);
                const double k = 1.0 / (0.707 + (double) clamp01 (s.filterReso) * 7.3);
                filterA1 = (float) (1.0 / (1.0 + g * (g + k)));
                filterA2 = (float) g * filterA1;
                filterA3 = (float) g * filterA2;
            }
            left = lowPass (left, filterState[0], filterState[1]);
            right = lowPass (right, filterState[2], filterState[3]);
        }

        float lowPass (float x, float& ic1, float& ic2) const noexcept
        {
            const float v3 = x - ic2;
            const float v1 = filterA1 * ic1 + filterA2 * v3;
            const float v2 = ic2 + filterA2 * ic1 + filterA3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return v2;
        }

        void applyGate (const GlitchSettings& s, float& left, float& right) noexcept
        {
            const int chops = std::clamp (s.gateChops, 1, 64);
            double phase = ((double) now - stepStart) / stepLength * (double) chops;
            phase -= std::floor (phase);
            const float target = phase < (double) std::clamp (s.gateWidth, 0.05f, 0.95f) ? 1.0f : 0.0f;
            // Edges take at least a third of a millisecond, and with Softness
            // up to a quarter of a chop.
            const double edgeSamples = std::max (0.0003 * sampleRate,
                (double) clamp01 (s.gateSoft) * 0.25 * stepLength / (double) chops);
            gateLevel += (float) (1.0 / (1.0 + edgeSamples)) * (target - gateLevel);
            left *= gateLevel;
            right *= gateLevel;
        }

        int64_t filled() const noexcept { return std::min (now + 1, capacity); }

        float readAt (const std::vector<float>& ring, double position) const noexcept
        {
            const double floor = std::floor (position);
            const float fraction = (float) (position - floor);
            int64_t i0 = (int64_t) floor % capacity;
            if (i0 < 0) i0 += capacity;
            const int64_t i1 = std::min ((int64_t) floor + 1, now) % capacity;
            const float a = ring[(size_t) i0];
            return a + (ring[(size_t) (i1 < 0 ? i1 + capacity : i1)] - a) * fraction;
        }

        double sampleRate = 44100.0;
        std::vector<float> ringL, ringR;
        int64_t capacity = 0, now = 0;
        bool started = false;
        int64_t lastTick = 0;
        uint32_t lastHeld = 0;
        int64_t heldCounter = 0;
        uint32_t activeMask = 0, replayMask = 0;
        std::array<LaneState, glitch::numLanes> lanes {};
        std::array<double, glitch::numLanes> heldStart {};
        std::array<int64_t, glitch::numLanes> heldId {};
        double stepStart = 0.0, stepLength = 4800.0;

        Head head, outgoing;
        int fadeSamples = 96, fadeLeft = 0, fadeTotal = 1;
        double nextAnchor = std::numeric_limits<double>::max();
        double sliceSpeed = 1.0;        // the slice's own speed (stutter's slide)
        float sliceGain = 1.0f;         // and level (stutter's fade)
        bool sliceSwells = false;
        bool forceAnchor = false;
        float crushAmount = 0.0f, filterAmount = 0.0f, gateAmount = 0.0f;

        int crushCount = 0;
        float crushHeldL = 0.0f, crushHeldR = 0.0f, crushLevels = 32.0f, crushBitsSeen = -1.0f;
        int filterCount = 0;
        float filterA1 = 0.0f, filterA2 = 0.0f, filterA3 = 0.0f;
        std::array<float, 4> filterState {};
        double filterPhase = 0.0;
        float gateLevel = 1.0f;
    };
}
