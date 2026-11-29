#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace dishsoap::music
{
    // Grid step in seconds for a beat division at a tempo:
    // division 1 = quarter note (one beat), 2 = eighth, 4 = sixteenth, …
    inline double gridStepSeconds (double bpm, double division) noexcept
    {
        return division > 0.0 ? (60.0 / bpm) / division : 0.0;
    }

    // Triplet = three in the space of two, so the step is 2/3 of the straight
    // one (divisor x1.5). Dotted = one and a half times as long (divisor /1.5).
    enum class GridFlavour { straight, triplet, dotted };

    inline double gridDivisorFor (double straightDivision, GridFlavour flavour) noexcept
    {
        switch (flavour)
        {
            case GridFlavour::triplet: return straightDivision * 1.5;
            case GridFlavour::dotted:  return straightDivision / 1.5;
            case GridFlavour::straight:
            default:                   return straightDivision;
        }
    }

    // Snap a time to the nearest grid line.
    inline double quantizeTime (double seconds, double stepSeconds) noexcept
    {
        if (stepSeconds <= 0.0)
            return seconds;
        return std::round (seconds / stepSeconds) * stepSeconds;
    }

    // ── Quantize with feel ────────────────────────────────────────────────────
    // Hard snapping every note to the grid is what makes programmed parts sound
    // machine-like. These three controls are how you keep the timing tidy
    // without flattening the performance:
    //
    //   strength  how far toward the grid a note moves. 1 = full snap, 0.5 =
    //             halves the error (keeps the player's feel, removes the
    //             sloppiness), 0 = untouched.
    //   swing     delays every OTHER grid slot. At 1.0 the pair sits 2:1, i.e.
    //             a triplet shuffle; the usual musical range is ~0.1-0.6.
    //   humanize  a small deterministic jitter, so the result is not perfectly
    //             even. Deterministic on (seed, index) rather than random, so
    //             re-running quantize with the same settings gives the same
    //             answer and the tests can assert it.
    struct QuantizeOptions
    {
        double strength        = 1.0;   // 0..1
        double swing           = 0.0;   // 0..1 of the way to a triplet feel
        double humanizeSeconds = 0.0;   // max absolute jitter either way
        unsigned int seed      = 0;
    };

    // Deterministic pseudo-random in [-1, 1] from two integers (SplitMix64
    // finalizer — good scatter, no state, same answer on every platform).
    inline double jitterFor (unsigned int seed, int index) noexcept
    {
        std::uint64_t x = (std::uint64_t) seed * 0x9E3779B97F4A7C15ull
                        + (std::uint64_t) (index + 1) * 0xBF58476D1CE4E5B9ull;
        x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 27; x *= 0x94D049BB133111EBull;
        x ^= x >> 31;
        // Top 53 bits → [0,1), then map to [-1,1).
        const double u = (double) (x >> 11) / 9007199254740992.0;
        return u * 2.0 - 1.0;
    }

    inline double quantizeTime (double seconds, double stepSeconds,
                                const QuantizeOptions& opts, int noteIndex) noexcept
    {
        if (stepSeconds <= 0.0)
            return seconds;

        const double slot   = std::round (seconds / stepSeconds);
        double       target = slot * stepSeconds;

        // Swing lands on the off-beat slots only. At swing = 1 the offset is
        // step/3, which turns an even pair into 2/3 + 1/3 — a triplet shuffle.
        if (opts.swing > 0.0 && std::fmod (std::abs (slot), 2.0) >= 0.5)
            target += opts.swing * stepSeconds / 3.0;

        const double strength = opts.strength < 0.0 ? 0.0 : (opts.strength > 1.0 ? 1.0 : opts.strength);
        double out = seconds + (target - seconds) * strength;

        if (opts.humanizeSeconds > 0.0)
            out += jitterFor (opts.seed, noteIndex) * opts.humanizeSeconds;

        return out < 0.0 ? 0.0 : out;
    }

    // ── Euclidean rhythms ─────────────────────────────────────────────────────
    // Spread `pulses` hits as evenly as possible over `steps` slots. This one
    // rule generates a startling number of real drum patterns: (16,4) is four
    // on the floor, (8,3) is the tresillo, (16,7) is a common hat pattern.
    // Rotation turns the SAME pattern into its other well-known forms - the
    // clave and its cousins are rotations of each other.
    //
    // Computed with the closed-form bucket test rather than Bjorklund's
    // recursion: slot i is a hit when the running pulse count ticks over. It
    // produces the same patterns and is far easier to read and to test.
    inline std::vector<bool> euclideanPattern (int steps, int pulses, int rotation = 0)
    {
        std::vector<bool> out;
        if (steps <= 0) return out;

        pulses = pulses < 0 ? 0 : (pulses > steps ? steps : pulses);
        out.assign ((size_t) steps, false);
        if (pulses == 0) return out;

        out[0] = true;   // the first slot always starts a pulse
        for (int i = 1; i < steps; ++i)
            if ((i * pulses) / steps != ((i - 1) * pulses) / steps)
                out[(size_t) i] = true;

        if (rotation != 0)
        {
            std::vector<bool> rot ((size_t) steps, false);
            for (int i = 0; i < steps; ++i)
                rot[(size_t) (((i + rotation) % steps + steps) % steps)] = out[(size_t) i];
            out.swap (rot);
        }

        return out;
    }

    // ── Full-kit drum generators ─────────────────────────────────────────────
    // Generator output is semantic rather than tied to General MIDI numbers;
    // the drum editor resolves these roles against the current pad map. That
    // keeps custom maps useful while making the pure rhythm logic testable.
    enum class DrumVoice { kick, snare, closedHat, openHat, lowTom, highTom, crash };

    struct DrumHit
    {
        DrumVoice voice = DrumVoice::kick;
        int slot = 0;
        float velocity = 0.8f;
    };

    inline std::vector<DrumHit> drumGroove (int style, int stepsPerBar, int bars = 1)
    {
        std::vector<DrumHit> out;
        if (stepsPerBar <= 0 || bars <= 0) return out;

        auto scaled = [stepsPerBar] (int reference16th)
        {
            return std::min (stepsPerBar - 1,
                             std::max (0, (int) std::lround (
                                 (double) reference16th * stepsPerBar / 16.0)));
        };
        auto add = [&] (int bar, DrumVoice voice, int reference16th, float velocity)
        {
            out.push_back ({ voice, bar * stepsPerBar + scaled (reference16th), velocity });
        };

        style = std::max (0, std::min (4, style));
        for (int bar = 0; bar < bars; ++bar)
        {
            // Hats establish the subdivision; each style edits density below.
            const int hatSpacing = style == 4 ? 1 : 2;
            for (int s = 0; s < 16; s += hatSpacing)
                if (! (s == 14 && style <= 1))
                    add (bar, DrumVoice::closedHat, s,
                         (s % 4 == 0) ? 0.82f : (style == 4 ? 0.58f : 0.68f));

            switch (style)
            {
                case 0: // four-on-the-floor
                    for (int s : { 0, 4, 8, 12 }) add (bar, DrumVoice::kick, s, 0.96f);
                    for (int s : { 4, 12 })       add (bar, DrumVoice::snare, s, 0.94f);
                    add (bar, DrumVoice::openHat, 14, 0.76f);
                    break;
                case 1: // backbeat / pop
                    for (int s : { 0, 6, 8, 11 }) add (bar, DrumVoice::kick, s, s == 0 ? 1.0f : 0.88f);
                    for (int s : { 4, 12 })       add (bar, DrumVoice::snare, s, 0.96f);
                    add (bar, DrumVoice::openHat, 14, 0.72f);
                    break;
                case 2: // half-time
                    for (int s : { 0, 7, 10 }) add (bar, DrumVoice::kick, s, s == 0 ? 1.0f : 0.86f);
                    add (bar, DrumVoice::snare, 8, 0.98f);
                    add (bar, DrumVoice::openHat, 14, 0.74f);
                    break;
                case 3: // breakbeat
                    for (int s : { 0, 3, 7, 10 }) add (bar, DrumVoice::kick, s, s == 0 ? 1.0f : 0.86f);
                    for (int s : { 4, 9, 12 })    add (bar, DrumVoice::snare, s, s == 9 ? 0.72f : 0.96f);
                    add (bar, DrumVoice::openHat, 15, 0.76f);
                    break;
                case 4: // trap-inspired, dense hats
                    for (int s : { 0, 7, 10, 14 }) add (bar, DrumVoice::kick, s, s == 0 ? 1.0f : 0.9f);
                    add (bar, DrumVoice::snare, 8, 0.98f);
                    add (bar, DrumVoice::snare, 15, 0.48f);
                    break;
                default: break;
            }
        }

        // Scaling a 16-slot reference onto a coarse/triplet bar can merge
        // positions. Keep the stronger hit instead of emitting doubles.
        std::sort (out.begin(), out.end(), [] (const DrumHit& a, const DrumHit& b)
        {
            if (a.slot != b.slot) return a.slot < b.slot;
            return (int) a.voice < (int) b.voice;
        });
        std::vector<DrumHit> unique;
        for (const auto& hit : out)
        {
            if (! unique.empty() && unique.back().slot == hit.slot
                && unique.back().voice == hit.voice)
                unique.back().velocity = std::max (unique.back().velocity, hit.velocity);
            else
                unique.push_back (hit);
        }
        return unique;
    }

    inline std::vector<DrumHit> drumFill (int style, int stepsPerBar)
    {
        std::vector<DrumHit> out;
        if (stepsPerBar <= 0) return out;
        auto scaled = [stepsPerBar] (int reference16th)
        {
            return std::min (stepsPerBar - 1,
                             std::max (0, (int) std::lround (
                                 (double) reference16th * stepsPerBar / 16.0)));
        };
        auto add = [&] (DrumVoice voice, int slot16, float velocity)
        {
            out.push_back ({ voice, scaled (slot16), velocity });
        };

        switch (std::max (0, std::min (3, style)))
        {
            case 0: // four-stroke snare pickup
                for (int i = 12; i < 16; ++i)
                    add (DrumVoice::snare, i, 0.62f + 0.11f * (float) (i - 12));
                break;
            case 1: // eight-stroke snare build
                for (int i = 8; i < 16; ++i)
                    add (DrumVoice::snare, i, 0.48f + 0.07f * (float) (i - 8));
                break;
            case 2: // descending tom run into the snare
                for (int i = 8; i < 12; ++i) add (DrumVoice::highTom, i, 0.76f + 0.04f * (float) (i - 8));
                for (int i = 12; i < 15; ++i) add (DrumVoice::lowTom, i, 0.82f + 0.05f * (float) (i - 12));
                add (DrumVoice::snare, 15, 1.0f);
                break;
            case 3: // syncopated break fill
                for (int i : { 8, 11 }) add (DrumVoice::kick, i, 0.9f);
                for (int i : { 9, 12, 14, 15 }) add (DrumVoice::snare, i, i == 15 ? 1.0f : 0.78f);
                add (DrumVoice::openHat, 13, 0.76f);
                break;
            default: break;
        }
        return out;
    }

    // ── Swung grid ────────────────────────────────────────────────────────────
    // Swing as a QUANTIZE option moves notes you already played onto a swung
    // grid. Swing as a GRID is the other half: the grid you DRAW onto is swung,
    // so notes land shuffled the moment you place them and never need
    // quantizing afterwards. Same offset rule as quantizeTime, so the two agree.
    inline double swungSlotTime (double slot, double stepSeconds, double swing) noexcept
    {
        double t = slot * stepSeconds;
        if (swing > 0.0 && std::fmod (std::abs (slot), 2.0) >= 0.5)
            t += swing * stepSeconds / 3.0;
        return t;
    }

    // Nearest swung slot to `seconds` (or the latest one at/below it when
    // floorOnly - that is the "which cell am I in" question, used for drawing).
    // Swung slots are unevenly spaced, so this checks the neighbours around the
    // straight-grid guess rather than dividing.
    inline double snapToSwungGrid (double seconds, double stepSeconds,
                                   double swing, bool floorOnly = false) noexcept
    {
        if (stepSeconds <= 0.0) return seconds;
        if (swing <= 0.0)
            return floorOnly ? std::floor (seconds / stepSeconds) * stepSeconds
                             : std::round (seconds / stepSeconds) * stepSeconds;

        const double guess = std::round (seconds / stepSeconds);
        double best = swungSlotTime (guess, stepSeconds, swing);
        double bestErr = 1.0e18;

        for (int d = -2; d <= 2; ++d)
        {
            const double t = swungSlotTime (guess + d, stepSeconds, swing);
            if (floorOnly)
            {
                // Latest slot that does not sit past the time asked about.
                if (t <= seconds + 1.0e-9 && (bestErr > 1.0e17 || t > best))
                { best = t; bestErr = 0.0; }
            }
            else
            {
                const double err = std::abs (t - seconds);
                if (err < bestErr) { bestErr = err; best = t; }
            }
        }

        return best < 0.0 ? 0.0 : best;
    }

    // ── Note probability ──────────────────────────────────────────────────────
    // Whether a note with `probability` (0..1) sounds on a given repetition.
    // Deterministic on (seed, noteIndex, repetition) rather than random, for
    // the same reason humanize is: playing a part twice without editing it
    // must sound the same, and the rule has to be testable. Different
    // repetitions of a LOOPING clip roll differently, which is the point - a
    // 50% hat should vary across the loop, not be decided once forever.
    // The one seed the app rolls probabilities with, shared by playback and MIDI
// export so the exported file matches what you heard.
inline constexpr unsigned int kProbabilitySeed = 0x50726F62u;   // 'Prob'

inline bool noteFires (unsigned int seed, int noteIndex, int repetition,
                           double probability) noexcept
    {
        if (probability >= 1.0) return true;
        if (probability <= 0.0) return false;
        // jitterFor gives [-1,1); map to [0,1) and compare.
        const double u = (jitterFor (seed, noteIndex * 7919 + repetition * 104729) + 1.0) * 0.5;
        return u < probability;
    }

    // ── Conditional note triggers ────────────────────────────────────────────
    // Conditions gate probability: a note must first be eligible on this pass,
    // then its probability roll decides whether it actually fires. Keeping this
    // pure lets arrangement playback, launcher cycles, and MIDI export share
    // exactly the same rule.
    enum class NoteCondition { always, fill, notFill, oneIn, previous, notPrevious };

    inline bool conditionAllows (NoteCondition condition, int cycle,
                                 int repetition, bool fillActive,
                                 bool previousFired) noexcept
    {
        switch (condition)
        {
            case NoteCondition::fill:        return fillActive;
            case NoteCondition::notFill:     return ! fillActive;
            case NoteCondition::oneIn:       return repetition % juce::jlimit (2, 8, cycle) == 0;
            case NoteCondition::previous:    return previousFired;
            case NoteCondition::notPrevious: return ! previousFired;
            case NoteCondition::always:      return true;
        }
        return true;
    }

    // ── Groove templates ──────────────────────────────────────────────────────
    // A groove is per-slot timing offsets over a repeating cycle (one bar at
    // the current grid, typically): slot 0 sits ON the grid, slot 1 lands 12%
    // late, and so on. Extracted from something that already feels right, then
    // used as the quantize TARGET - a generalised swing, learned from playing
    // instead of dialled in.
    struct GrooveTemplate
    {
        int cycle = 0;                   // slots per repeat; 0 = no groove
        std::vector<double> offsets;     // per-slot offset, fractions of a step (-0.5..0.5)

        bool valid() const noexcept { return cycle > 0 && (int) offsets.size() == cycle; }
    };

    // Learn a groove from note start times: each note votes for its nearest
    // slot's offset; a slot's offset is the average of its votes; slots nobody
    // played stay on the grid. Offsets clamp to half a step either way, so one
    // wild outlier cannot fold a slot onto its neighbour.
    inline GrooveTemplate extractGroove (const std::vector<double>& times,
                                         double stepSeconds, int cycle) noexcept
    {
        GrooveTemplate g;
        if (stepSeconds <= 0.0 || cycle <= 0)
            return g;
        g.cycle = cycle;
        g.offsets.assign ((size_t) cycle, 0.0);
        std::vector<int> counts ((size_t) cycle, 0);

        for (double t : times)
        {
            const double slot = std::round (t / stepSeconds);
            const int idx = (int) (((long long) slot % cycle) + cycle) % cycle;
            double off = (t - slot * stepSeconds) / stepSeconds;
            if (off < -0.5) off = -0.5;
            if (off >  0.5) off =  0.5;
            g.offsets[(size_t) idx] += off;
            ++counts[(size_t) idx];
        }
        for (int i = 0; i < cycle; ++i)
            if (counts[(size_t) i] > 0)
                g.offsets[(size_t) i] /= (double) counts[(size_t) i];
        return g;
    }

    // Quantize onto a groove: the target is the slot's grid line PLUS its
    // learned offset. Strength/humanize behave exactly as in plain quantize;
    // a groove replaces swing (it IS a generalised swing), so opts.swing is
    // ignored when the groove is valid.
    inline double quantizeTime (double seconds, double stepSeconds,
                                const GrooveTemplate& groove,
                                const QuantizeOptions& opts, int noteIndex) noexcept
    {
        if (stepSeconds <= 0.0)
            return seconds;
        if (! groove.valid())
            return quantizeTime (seconds, stepSeconds, opts, noteIndex);

        const double slot = std::round (seconds / stepSeconds);
        const int idx = (int) (((long long) slot % groove.cycle) + groove.cycle) % groove.cycle;
        const double target = (slot + groove.offsets[(size_t) idx]) * stepSeconds;

        const double strength = opts.strength < 0.0 ? 0.0 : (opts.strength > 1.0 ? 1.0 : opts.strength);
        double out = seconds + (target - seconds) * strength;
        if (opts.humanizeSeconds > 0.0)
            out += jitterFor (opts.seed, noteIndex) * opts.humanizeSeconds;
        return out < 0.0 ? 0.0 : out;
    }

    // Trimming a note's START keeps its END fixed: the start moves by `delta`
    // and the length shrinks to match. Clamped to [0, end - minLength] so the
    // start can never pass its own end (which would invert the note) or go
    // negative. Returns the new start; the caller derives length = end - start.
    inline double trimStartTo (double origStart, double origLength,
                               double delta, double minLength = 0.02) noexcept
    {
        const double end = origStart + origLength;
        double s = origStart + delta;
        if (s < 0.0)                 s = 0.0;
        if (s > end - minLength)     s = end - minLength;
        return s < 0.0 ? 0.0 : s;
    }

    // Arrangement loop gesture: an unlooped clip's original right edge is its
    // content boundary for the duration of a drag. Crossing it by a visible
    // threshold turns that original span into the repeat unit.
    inline bool rightEdgeDragCreatesLoop (double originalLength, double newLength,
                                          double visibleThreshold) noexcept
    {
        return originalLength > 0.0
            && newLength > originalLength + juce::jmax (0.0, visibleThreshold);
    }

    // ── Choke groups ──────────────────────────────────────────────────────────
    // A closed hi-hat cuts the open one: notes sharing a choke group never
    // overlap, the newer hit ends the older. Expressed as pure span arithmetic
    // so it can be tested without an engine: truncate each span so it stops
    // where the next one in the same group starts.
    struct TimedSpan { double start = 0.0, length = 0.0; };

    struct MpeZone
    {
        bool enabled = false;
        bool upper = false;
        int members = 15;
        int pitchRange = 48;
    };

    inline std::vector<int> mpeMemberChannels (const MpeZone& zone)
    {
        const int count = std::clamp (zone.members, 1, 15);
        std::vector<int> channels;
        channels.reserve ((size_t) count);
        for (int i = 0; i < count; ++i)
            channels.push_back (zone.upper ? 15 - i : 2 + i);
        return channels;
    }

    // Allocate a member channel to each note in chronological order. A channel
    // becomes reusable at note-off; if every member is busy, steal the voice
    // that finishes soonest. Stable tie-breaking keeps playback and export
    // byte-for-byte deterministic.
    inline std::vector<int> allocateMpeChannels (const std::vector<TimedSpan>& notes,
                                                 const MpeZone& zone)
    {
        std::vector<int> result (notes.size(), zone.upper ? 16 : 1);
        if (! zone.enabled || notes.empty())
            return result;

        const auto channels = mpeMemberChannels (zone);
        std::vector<double> freeAt (channels.size(), -std::numeric_limits<double>::infinity());
        std::vector<size_t> order (notes.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            return notes[a].start < notes[b].start;
        });

        for (const size_t noteIndex : order)
        {
            size_t chosen = 0;
            bool foundFree = false;
            for (size_t c = 0; c < channels.size(); ++c)
                if (freeAt[c] <= notes[noteIndex].start + 1.0e-9)
                {
                    chosen = c;
                    foundFree = true;
                    break;
                }
            if (! foundFree)
                chosen = (size_t) std::distance (
                    freeAt.begin(), std::min_element (freeAt.begin(), freeAt.end()));

            result[noteIndex] = channels[chosen];
            freeAt[chosen] = notes[noteIndex].start
                           + std::max (0.0, notes[noteIndex].length);
        }
        return result;
    }

    // A stolen MPE member channel cannot keep its old note alive: subsequent
    // pitch/pressure on that channel would bend both voices. Truncate the old
    // span at the stealing note-on, which makes the scheduled note-off match
    // the allocator's ownership transfer.
    inline void applyMpeVoiceSteals (std::vector<TimedSpan>& notes,
                                     const std::vector<int>& channels,
                                     double minLength = 0.001) noexcept
    {
        if (notes.size() != channels.size()) return;
        std::vector<size_t> order (notes.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        { return notes[a].start < notes[b].start; });
        std::array<int, 17> owner {};
        owner.fill (-1);
        for (const size_t index : order)
        {
            const int channel = channels[index];
            if (channel < 1 || channel > 16) continue;
            const int previous = owner[(size_t) channel];
            if (previous >= 0)
            {
                auto& old = notes[(size_t) previous];
                if (old.start + old.length > notes[index].start)
                    old.length = std::max (minLength, notes[index].start - old.start);
            }
            owner[(size_t) channel] = (int) index;
        }
    }

    // `spans` must be sorted by start. Zero-length results are avoided by
    // leaving a minimum sliver - a note truncated to nothing would be a silent
    // hit rather than a choked one.
    inline void applyChoke (std::vector<TimedSpan>& spans, double minLength = 0.001) noexcept
    {
        for (size_t i = 0; i + 1 < spans.size(); ++i)
        {
            const double gap = spans[i + 1].start - spans[i].start;
            if (gap > 0.0 && spans[i].length > gap)
                spans[i].length = gap < minLength ? minLength : gap;
        }
    }

    // Legato: stretch (or shrink) each span so it runs exactly into the next
    // one. Unlike choke, this also LENGTHENS - that is the point, it closes the
    // gaps in a detached line. The last span keeps its own length, since there
    // is nothing after it to run into.
    inline void applyLegato (std::vector<TimedSpan>& spans, double minLength = 0.02) noexcept
    {
        for (size_t i = 0; i + 1 < spans.size(); ++i)
        {
            const double gap = spans[i + 1].start - spans[i].start;
            spans[i].length = gap > minLength ? gap : minLength;
        }
    }

    // ── Velocity shaping ──────────────────────────────────────────────────────
    // A linear ramp across n items: index 0 gives `from`, index n-1 gives `to`.
    inline double rampAt (int index, int count, double from, double to) noexcept
    {
        if (count <= 1) return to;
        const double t = (double) index / (double) (count - 1);
        return from + (to - from) * t;
    }

    // Pull values toward their mean. amount 1 = unchanged, 0 = everything flat
    // at the mean, >1 exaggerates the differences.
    inline double compressToward (double value, double mean, double amount) noexcept
    {
        return mean + (value - mean) * amount;
    }

    // ── Bars & beats ──────────────────────────────────────────────────────────
    // Tempo (bpm) is quarter-notes per minute, the universal convention. A
    // "beat" is one time-signature denominator unit (a quarter in 4/4, an eighth
    // in 6/8); a bar is `num` of them.
    struct TimeSig { int num = 4, den = 4; };

    inline double secondsPerQuarter (double bpm) noexcept { return 60.0 / bpm; }

    inline double secondsPerBeat (double bpm, TimeSig ts) noexcept
    {
        const int den = ts.den < 1 ? 4 : ts.den;
        return secondsPerQuarter (bpm) * 4.0 / (double) den;
    }

    inline double secondsPerBar (double bpm, TimeSig ts) noexcept
    {
        const int num = ts.num < 1 ? 1 : ts.num;
        return secondsPerBeat (bpm, ts) * (double) num;
    }

    // Musical position: 1-based bar and beat, plus a tick = thousandths of a
    // beat (000..999, truncated so it never carries to a phantom extra beat).
    struct BarBeat { int bar = 1, beat = 1, tick = 0; };

    // ── Tempo / meter maps ─────────────────────────────────────────────────────
    // Musical positions are quarter-note beats. A tempo point controls the
    // segment beginning at `quarter`; `linearToNext` makes BPM ramp linearly in
    // MUSICAL time to the next point. Integrating 60 / bpm gives exact wall-clock
    // time for ramps, and the inverse uses the matching exponential.
    struct TempoPoint
    {
        double quarter = 0.0;
        double bpm = 120.0;
        bool linearToNext = false;
    };

    struct TempoMap
    {
        TempoMap (double initialBpm = 120.0)
            : points { { 0.0, saneBpm (initialBpm), false } } {}

        explicit TempoMap (std::vector<TempoPoint> p)
            : points (std::move (p))
        {
            normalise();
        }

        std::vector<TempoPoint> points;

        static double saneBpm (double value) noexcept
        {
            return std::isfinite (value) && value > 0.0 ? value : 120.0;
        }

        void normalise()
        {
            for (auto& p : points)
            {
                if (! std::isfinite (p.quarter)) p.quarter = 0.0;
                p.quarter = std::max (0.0, p.quarter);
                p.bpm = saneBpm (p.bpm);
            }

            std::stable_sort (points.begin(), points.end(),
                              [] (const auto& a, const auto& b)
                              { return a.quarter < b.quarter; });

            // Last writer wins when two edits land on the same musical instant.
            std::vector<TempoPoint> unique;
            unique.reserve (points.size() + 1);
            for (const auto& p : points)
            {
                if (! unique.empty() && std::abs (unique.back().quarter - p.quarter) < 1.0e-9)
                    unique.back() = p;
                else
                    unique.push_back (p);
            }
            points = std::move (unique);

            if (points.empty() || points.front().quarter > 1.0e-9)
                points.insert (points.begin(), { 0.0, points.empty() ? 120.0 : points.front().bpm, false });
            else
                points.front().quarter = 0.0;
        }

        double bpmAtQuarter (double quarter) const noexcept
        {
            const auto i = segmentForQuarter (quarter);
            if (i + 1 >= points.size() || ! points[i].linearToNext)
                return points[i].bpm;

            const auto& a = points[i];
            const auto& b = points[i + 1];
            const double span = b.quarter - a.quarter;
            if (span <= 0.0)
                return b.bpm;
            const double t = std::clamp ((quarter - a.quarter) / span, 0.0, 1.0);
            return a.bpm + (b.bpm - a.bpm) * t;
        }

        double toSeconds (double quarter) const noexcept
        {
            if (quarter == 0.0)
                return 0.0;
            if (quarter < 0.0)
                return quarter * 60.0 / points.front().bpm;

            double seconds = 0.0;
            for (size_t i = 0; i < points.size(); ++i)
            {
                const double begin = points[i].quarter;
                const double end = i + 1 < points.size() ? points[i + 1].quarter : quarter;
                if (quarter <= begin)
                    break;
                const double usedEnd = std::min (quarter, end);
                seconds += segmentSeconds (points[i],
                                           i + 1 < points.size() ? &points[i + 1] : nullptr,
                                           usedEnd - begin);
                if (quarter <= end)
                    break;
            }
            return seconds;
        }

        double toQuarters (double seconds) const noexcept
        {
            if (seconds == 0.0)
                return 0.0;
            if (seconds < 0.0)
                return seconds * points.front().bpm / 60.0;

            double elapsed = 0.0;
            for (size_t i = 0; i < points.size(); ++i)
            {
                const bool last = i + 1 >= points.size();
                const double span = last ? std::numeric_limits<double>::infinity()
                                         : points[i + 1].quarter - points[i].quarter;
                const double duration = last ? std::numeric_limits<double>::infinity()
                                             : segmentSeconds (points[i], &points[i + 1], span);
                if (seconds <= elapsed + duration)
                    return points[i].quarter
                         + segmentQuarters (points[i], last ? nullptr : &points[i + 1],
                                            seconds - elapsed);
                elapsed += duration;
            }
            return 0.0; // `normalise` guarantees at least one point.
        }

        double secondsBetween (double fromQuarter, double toQuarter) const noexcept
        {
            return toSeconds (toQuarter) - toSeconds (fromQuarter);
        }

        double quartersBetweenSeconds (double fromSeconds, double durationSeconds) const noexcept
        {
            return toQuarters (fromSeconds + durationSeconds) - toQuarters (fromSeconds);
        }

    private:
        size_t segmentForQuarter (double quarter) const noexcept
        {
            auto it = std::upper_bound (points.begin(), points.end(), quarter,
                                        [] (double q, const TempoPoint& p)
                                        { return q < p.quarter; });
            return it == points.begin() ? 0u : (size_t) std::distance (points.begin(), it) - 1u;
        }

        static double segmentSeconds (const TempoPoint& a, const TempoPoint* next,
                                      double quarterSpan) noexcept
        {
            if (quarterSpan <= 0.0)
                return 0.0;
            if (next == nullptr || ! a.linearToNext)
                return quarterSpan * 60.0 / saneBpm (a.bpm);

            const double fullSpan = next->quarter - a.quarter;
            const double slope = fullSpan > 0.0 ? (next->bpm - a.bpm) / fullSpan : 0.0;
            if (std::abs (slope) < 1.0e-12)
                return quarterSpan * 60.0 / saneBpm (a.bpm);

            const double endBpm = saneBpm (a.bpm + slope * quarterSpan);
            return 60.0 * std::log (endBpm / saneBpm (a.bpm)) / slope;
        }

        static double segmentQuarters (const TempoPoint& a, const TempoPoint* next,
                                       double seconds) noexcept
        {
            if (seconds <= 0.0)
                return 0.0;
            if (next == nullptr || ! a.linearToNext)
                return seconds * saneBpm (a.bpm) / 60.0;

            const double fullSpan = next->quarter - a.quarter;
            const double slope = fullSpan > 0.0 ? (next->bpm - a.bpm) / fullSpan : 0.0;
            if (std::abs (slope) < 1.0e-12)
                return seconds * saneBpm (a.bpm) / 60.0;

            return saneBpm (a.bpm) * std::expm1 (seconds * slope / 60.0) / slope;
        }
    };

    struct TimeSignaturePoint
    {
        double quarter = 0.0;
        TimeSig signature;
    };

    struct TimeSignatureMap
    {
        TimeSignatureMap (TimeSig initial = {})
            : points { { 0.0, sanitise (initial) } } {}

        explicit TimeSignatureMap (std::vector<TimeSignaturePoint> p)
            : points (std::move (p))
        {
            normalise();
        }

        std::vector<TimeSignaturePoint> points;

        static TimeSig sanitise (TimeSig ts) noexcept
        {
            ts.num = std::clamp (ts.num, 1, 32);
            switch (ts.den)
            {
                case 1: case 2: case 4: case 8: case 16: case 32: break;
                default: ts.den = 4; break;
            }
            return ts;
        }

        void normalise()
        {
            for (auto& p : points)
            {
                if (! std::isfinite (p.quarter)) p.quarter = 0.0;
                p.quarter = std::max (0.0, p.quarter);
                p.signature = sanitise (p.signature);
            }
            std::stable_sort (points.begin(), points.end(),
                              [] (const auto& a, const auto& b)
                              { return a.quarter < b.quarter; });
            std::vector<TimeSignaturePoint> unique;
            unique.reserve (points.size() + 1);
            for (const auto& p : points)
            {
                if (! unique.empty() && std::abs (unique.back().quarter - p.quarter) < 1.0e-9)
                    unique.back() = p;
                else
                    unique.push_back (p);
            }
            points = std::move (unique);
            if (points.empty() || points.front().quarter > 1.0e-9)
                points.insert (points.begin(), { 0.0, points.empty() ? TimeSig{} : points.front().signature });
            else
                points.front().quarter = 0.0;
        }

        TimeSig atQuarter (double quarter) const noexcept
        {
            auto it = std::upper_bound (points.begin(), points.end(), quarter,
                                        [] (double q, const TimeSignaturePoint& p)
                                        { return q < p.quarter; });
            return (it == points.begin() ? points.front() : *std::prev (it)).signature;
        }

        double quartersPerBeatAt (double quarter) const noexcept
        {
            return 4.0 / (double) atQuarter (quarter).den;
        }

        double quartersPerBarAt (double quarter) const noexcept
        {
            const auto ts = atQuarter (quarter);
            return (double) ts.num * 4.0 / (double) ts.den;
        }

        double segmentStartAt (double quarter) const noexcept
        {
            return points[segmentIndexAt (quarter)].quarter;
        }

        double beatStartAtOrBefore (double quarter) const noexcept
        {
            const double segment = segmentStartAt (quarter);
            const double step = quartersPerBeatAt (quarter);
            return segment + std::floor ((quarter - segment) / step + 1.0e-10) * step;
        }

        double barStartAtOrBefore (double quarter) const noexcept
        {
            const double segment = segmentStartAt (quarter);
            const double step = quartersPerBarAt (quarter);
            return segment + std::floor ((quarter - segment) / step + 1.0e-10) * step;
        }

        double nextBeatAtOrAfter (double quarter) const noexcept
        {
            double q = beatStartAtOrBefore (quarter);
            if (q < quarter - 1.0e-9)
                q += quartersPerBeatAt (quarter);
            if (const size_t i = segmentIndexAt (quarter); i + 1 < points.size())
                q = std::min (q, points[i + 1].quarter);
            return q;
        }

        double nextBarAtOrAfter (double quarter) const noexcept
        {
            double q = barStartAtOrBefore (quarter);
            if (q < quarter - 1.0e-9)
                q += quartersPerBarAt (quarter);
            if (const size_t i = segmentIndexAt (quarter); i + 1 < points.size())
                q = std::min (q, points[i + 1].quarter);
            return q;
        }

        // Meter changes restart bar counting at their position. The editor
        // snaps inserted changes to a bar boundary, so this is also conventional
        // DAW behaviour rather than an ambiguous partial bar.
        BarBeat toBarBeatAtQuarter (double quarter) const noexcept
        {
            if (quarter < 0.0)
                return {};

            long long completedBars = 0;
            for (size_t i = 0; i < points.size(); ++i)
            {
                const double begin = points[i].quarter;
                const double end = i + 1 < points.size() ? points[i + 1].quarter : quarter;
                const double qPerBeat = 4.0 / (double) points[i].signature.den;
                const double qPerBar = qPerBeat * (double) points[i].signature.num;
                if (quarter < end || i + 1 == points.size())
                {
                    // Count whole ticks (thousandths of a beat) from the meter
                    // change, with a little tolerance: a position meant to sit
                    // on a tick can arrive a hair below it from a seconds-to-
                    // beats conversion, and flooring that read beat 1.9 as
                    // ".899" (and a bar line as "x.4.999"). Bar and beat come
                    // from the same count, so they always agree.
                    const double local = std::max (0.0, quarter - begin);
                    const long long ticksPerBar = (long long) std::max (1, points[i].signature.num) * 1000;
                    const long long ticks = (long long) std::floor (local / qPerBeat * 1000.0 + 1.0e-4);
                    const long long barOffset = ticks / ticksPerBar;
                    const long long inBar = ticks - barOffset * ticksPerBar;
                    return { (int) (completedBars + barOffset + 1),
                             (int) (inBar / 1000) + 1,
                             (int) (inBar % 1000) };
                }
                completedBars += (long long) std::ceil ((end - begin) / qPerBar - 1.0e-10);
            }
            return {};
        }

    private:
        size_t segmentIndexAt (double quarter) const noexcept
        {
            auto it = std::upper_bound (points.begin(), points.end(), quarter,
                                        [] (double q, const TimeSignaturePoint& p)
                                        { return q < p.quarter; });
            return it == points.begin() ? 0u : (size_t) std::distance (points.begin(), it) - 1u;
        }
    };

    struct KeySignature
    {
        int root = 0; // pitch class, C=0
        int mode = 0; // 0 none, 1 major, 2 minor, then editor modal indices
    };

    struct KeySignaturePoint
    {
        double quarter = 0.0;
        KeySignature signature;
    };

    struct KeySignatureMap
    {
        KeySignatureMap (KeySignature initial = {})
            : points { { 0.0, sanitise (initial) } } {}

        explicit KeySignatureMap (std::vector<KeySignaturePoint> p)
            : points (std::move (p)) { normalise(); }

        std::vector<KeySignaturePoint> points;

        static KeySignature sanitise (KeySignature key) noexcept
        {
            key.root = ((key.root % 12) + 12) % 12;
            key.mode = std::clamp (key.mode, 0, 7);
            return key;
        }

        void normalise()
        {
            for (auto& point : points)
            {
                if (! std::isfinite (point.quarter)) point.quarter = 0.0;
                point.quarter = std::max (0.0, point.quarter);
                point.signature = sanitise (point.signature);
            }
            std::stable_sort (points.begin(), points.end(), [] (const auto& a, const auto& b)
            {
                return a.quarter < b.quarter;
            });
            std::vector<KeySignaturePoint> unique;
            for (const auto& point : points)
                if (! unique.empty()
                    && std::abs (unique.back().quarter - point.quarter) < 1.0e-9)
                    unique.back() = point;
                else
                    unique.push_back (point);
            points = std::move (unique);
            if (points.empty() || points.front().quarter > 1.0e-9)
                points.insert (points.begin(), { 0.0,
                    points.empty() ? KeySignature{} : points.front().signature });
            else
                points.front().quarter = 0.0;
        }

        KeySignature atQuarter (double quarter) const noexcept
        {
            auto it = std::upper_bound (points.begin(), points.end(), quarter,
                [] (double q, const KeySignaturePoint& point) { return q < point.quarter; });
            return (it == points.begin() ? points.front() : *std::prev (it)).signature;
        }
    };

    inline BarBeat toBarBeat (double seconds, double bpm, TimeSig ts) noexcept
    {
        const double spb = secondsPerBeat (bpm, ts);
        if (spb <= 0.0 || seconds < 0.0)
            return {};

        const int    beatsPerBar = ts.num < 1 ? 1 : ts.num;
        const double totalBeats  = seconds / spb;
        const long long whole    = (long long) std::floor (totalBeats);
        const int bar  = (int) (whole / beatsPerBar);
        const int beat = (int) (whole % beatsPerBar);
        const int tick = (int) ((totalBeats - (double) whole) * 1000.0);
        return { bar + 1, beat + 1, tick };
    }

    // Scale membership. mode: 0 = off (everything passes), then the rows below.
    // root: 0 = C … 11 = B.
    inline bool isInScale (int midiNote, int root, int mode) noexcept
    {
        if (mode == 0)
            return true;

        static constexpr bool scales[][12] {
            { 1,0,1,0,1,1,0,1,0,1,0,1 },   // 1 major (Ionian)
            { 1,0,1,1,0,1,0,1,1,0,1,0 },   // 2 natural minor (Aeolian)
            { 1,0,1,1,0,1,0,1,0,1,1,0 },   // 3 Dorian
            { 1,1,0,1,0,1,0,1,1,0,1,0 },   // 4 Phrygian
            { 1,0,1,0,1,0,1,1,0,1,0,1 },   // 5 Lydian
            { 1,0,1,0,1,1,0,1,0,1,1,0 },   // 6 Mixolydian
            { 1,0,1,0,1,0,0,1,0,1,0,0 },   // 7 major pentatonic
        };
        const int count = (int) (sizeof (scales) / sizeof (scales[0]));
        if (mode < 1 || mode > count)
            return true;

        const int degree = ((midiNote - root) % 12 + 12) % 12;
        return scales[mode - 1][degree];
    }

    // Scale degrees (semitone offsets from the root) for a mode, used by the
    // melody/arp generators. Defaults to the major scale when mode is 0 (off).
    inline std::vector<int> scaleDegrees (int mode)
    {
        std::vector<int> out;
        const int m = (mode == 0 ? 1 : mode);
        for (int s = 0; s < 12; ++s)
            if (isInScale (s, 0, m))
                out.push_back (s);
        return out;
    }

    // The nearest note (searching outward, preferring downward) that is in
    // the scale — used when drawing with scale-snap on.
    inline int snapToScale (int midiNote, int root, int mode) noexcept
    {
        if (isInScale (midiNote, root, mode))
            return midiNote;

        for (int d = 1; d < 12; ++d)
        {
            if (midiNote - d >= 0   && isInScale (midiNote - d, root, mode)) return midiNote - d;
            if (midiNote + d <= 127 && isInScale (midiNote + d, root, mode)) return midiNote + d;
        }
        return midiNote;
    }

    inline const char* noteName (int midiNote) noexcept
    {
        static const char* names[12] { "C", "C#", "D", "D#", "E", "F",
                                       "F#", "G", "G#", "A", "A#", "B" };
        return names[((midiNote % 12) + 12) % 12];
    }

    // Octave number for a MIDI note under the convention used everywhere in the
    // app: middle C (MIDI 60) is C3. That matches JUCE's getMidiNoteName default
    // (octaveForMiddleC = 3), which every other display here already passes, and
    // it makes the GM drum map read correctly (note 36 = C1 Kick).
    inline int octaveOf (int midiNote) noexcept     { return midiNote / 12 - 2; }
}
