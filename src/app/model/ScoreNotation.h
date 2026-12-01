#pragma once

#include "MusicMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace dishsoap::notation
{
    enum class Clef { treble, bass };

    struct SpelledPitch
    {
        int midi = 60;
        int pitchClass = 0;
        int octave = 4;
        int diatonicIndex = 28; // C4 = octave * 7 + scale degree
        int accidental = 0;     // -1 flat, 0 natural, +1 sharp
        Clef clef = Clef::treble;
    };

    inline int floorDiv (int value, int divisor) noexcept
    {
        const int quotient = value / divisor;
        const int remainder = value % divisor;
        return remainder < 0 ? quotient - 1 : quotient;
    }

    inline SpelledPitch spellPitch (int midiNote, bool preferFlats = false) noexcept
    {
        static constexpr std::array<int, 12> sharpDegree {
            0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
        static constexpr std::array<int, 12> sharpAccidental {
            0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
        static constexpr std::array<int, 12> flatDegree {
            0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
        static constexpr std::array<int, 12> flatAccidental {
            0, -1, 0, -1, 0, 0, -1, 0, -1, 0, -1, 0 };

        SpelledPitch result;
        result.midi = std::clamp (midiNote, 0, 127);
        result.pitchClass = result.midi % 12;
        result.octave = result.midi / 12 - 1;
        const int degree = preferFlats ? flatDegree[(size_t) result.pitchClass]
                                       : sharpDegree[(size_t) result.pitchClass];
        result.accidental = preferFlats ? flatAccidental[(size_t) result.pitchClass]
                                        : sharpAccidental[(size_t) result.pitchClass];
        result.diatonicIndex = result.octave * 7 + degree;
        result.clef = result.midi >= 60 ? Clef::treble : Clef::bass;
        return result;
    }

    inline int bottomLineDiatonic (Clef clef) noexcept
    {
        // Treble bottom line E4; bass bottom line G2.
        return clef == Clef::treble ? 30 : 18;
    }

    inline int staffStep (const SpelledPitch& pitch, Clef clef) noexcept
    {
        return pitch.diatonicIndex - bottomLineDiatonic (clef);
    }

    inline int naturalMidiForStaffStep (int step, Clef clef) noexcept
    {
        static constexpr std::array<int, 7> semitones { 0, 2, 4, 5, 7, 9, 11 };
        const int diatonic = bottomLineDiatonic (clef) + step;
        const int octave = floorDiv (diatonic, 7);
        const int degree = diatonic - octave * 7;
        return std::clamp ((octave + 1) * 12 + semitones[(size_t) degree], 0, 127);
    }

    inline bool keyPrefersFlats (int rootPitchClass, int mode) noexcept
    {
        if (mode == 0)
            return false; // chromatic/no-key view uses the predictable sharp spelling
        const int root = ((rootPitchClass % 12) + 12) % 12;
        // Modal keys inherit the accidentals of their relative major. The
        // pentatonic picker uses the major-pentatonic spelling of its root.
        static constexpr std::array<int, 8> relativeMajorOffset {
            0, 0, 3, 10, 8, 7, 5, 0
        };
        const int relativeMajor = (root
            + relativeMajorOffset[(size_t) std::clamp (mode, 0, 7)]) % 12;
        return relativeMajor == 1 || relativeMajor == 3 || relativeMajor == 5
            || relativeMajor == 6 || relativeMajor == 8 || relativeMajor == 10;
    }

    struct Duration
    {
        int denominator = 4; // 1 whole, 2 half, 4 quarter, 8 eighth...
        int dots = 0;
        double quarters = 1.0;

        bool openHead() const noexcept { return denominator <= 2; }
        bool hasStem() const noexcept { return denominator >= 2; }
        int flags() const noexcept
        {
            if (denominator <= 4) return 0;
            int value = denominator, count = 0;
            while (value > 4) { value /= 2; ++count; }
            return count;
        }
    };

    struct TupletMembership
    {
        int group = 0;
        int number = 3;
        int inTimeOf = 2;
    };

    inline bool validTupletMembership (const TupletMembership& membership) noexcept
    {
        return membership.group > 0 && membership.number >= 2
            && membership.number <= 32 && membership.inTimeOf >= 1
            && membership.inTimeOf <= 32 && membership.number != membership.inTimeOf;
    }

    inline std::vector<TupletMembership> normaliseTupletMemberships (
        std::vector<TupletMembership> memberships)
    {
        memberships.erase (std::remove_if (memberships.begin(), memberships.end(),
            [] (const auto& membership) { return ! validTupletMembership (membership); }),
            memberships.end());
        std::stable_sort (memberships.begin(), memberships.end(), [] (const auto& a, const auto& b)
        {
            return a.group < b.group;
        });
        memberships.erase (std::unique (memberships.begin(), memberships.end(),
            [] (const auto& a, const auto& b) { return a.group == b.group; }),
            memberships.end());
        return memberships;
    }

    inline std::string encodeTupletMemberships (
        std::vector<TupletMembership> memberships)
    {
        memberships = normaliseTupletMemberships (std::move (memberships));
        std::string result;
        for (const auto& membership : memberships)
        {
            if (! result.empty()) result += ',';
            result += std::to_string (membership.group) + ':'
                + std::to_string (membership.number) + ':'
                + std::to_string (membership.inTimeOf);
        }
        return result;
    }

    inline std::vector<TupletMembership> parseTupletMemberships (const std::string& text)
    {
        std::vector<TupletMembership> result;
        size_t cursor = 0;
        const auto parsePositive = [&text] (size_t begin, size_t end, int& value)
        {
            if (begin >= end) return false;
            long long parsed = 0;
            for (size_t index = begin; index < end; ++index)
            {
                const char character = text[index];
                if (character < '0' || character > '9') return false;
                parsed = parsed * 10 + (long long) (character - '0');
                if (parsed > std::numeric_limits<int>::max()) return false;
            }
            value = (int) parsed;
            return true;
        };
        while (cursor < text.size())
        {
            const size_t end = text.find (',', cursor);
            const size_t tokenEnd = end == std::string::npos ? text.size() : end;
            const size_t first = text.find (':', cursor);
            const size_t second = first == std::string::npos
                ? std::string::npos : text.find (':', first + 1);
            TupletMembership membership;
            if (first < tokenEnd && second < tokenEnd
                && parsePositive (cursor, first, membership.group)
                && parsePositive (first + 1, second, membership.number)
                && parsePositive (second + 1, tokenEnd, membership.inTimeOf)
                && validTupletMembership (membership))
                result.push_back (membership);
            if (end == std::string::npos) break;
            cursor = end + 1;
        }
        return normaliseTupletMemberships (std::move (result));
    }

    inline std::vector<int> parsePositiveGroupIds (const std::string& text)
    {
        std::vector<int> result;
        size_t cursor = 0;
        while (cursor < text.size())
        {
            const size_t end = text.find (',', cursor);
            const size_t tokenEnd = end == std::string::npos ? text.size() : end;
            long long value = 0;
            bool valid = tokenEnd > cursor;
            for (size_t index = cursor; valid && index < tokenEnd; ++index)
            {
                const char character = text[index];
                valid = character >= '0' && character <= '9';
                if (valid)
                {
                    value = value * 10 + (long long) (character - '0');
                    valid = value <= std::numeric_limits<int>::max();
                }
            }
            if (valid && value > 0) result.push_back ((int) value);
            if (end == std::string::npos) break;
            cursor = end + 1;
        }
        std::sort (result.begin(), result.end());
        result.erase (std::unique (result.begin(), result.end()), result.end());
        return result;
    }

    inline std::string encodePositiveGroupIds (std::vector<int> groups)
    {
        groups.erase (std::remove_if (groups.begin(), groups.end(),
            [] (int group) { return group <= 0; }), groups.end());
        std::sort (groups.begin(), groups.end());
        groups.erase (std::unique (groups.begin(), groups.end()), groups.end());
        std::string result;
        for (const int group : groups)
        {
            if (! result.empty()) result += ',';
            result += std::to_string (group);
        }
        return result;
    }

    inline Duration classifyDuration (double quarterLength) noexcept
    {
        Duration best;
        double bestError = std::numeric_limits<double>::max();
        for (const int denominator : { 1, 2, 4, 8, 16, 32 })
            for (int dots = 0; dots <= 1; ++dots)
            {
                const double base = 4.0 / (double) denominator;
                const double candidate = base * (dots == 0 ? 1.0 : 1.5);
                const double error = std::abs (std::log (
                    std::max (1.0e-6, quarterLength) / candidate));
                if (error < bestError)
                {
                    bestError = error;
                    best = { denominator, dots, candidate };
                }
            }
        return best;
    }

    enum class DynamicLevel { pp = 0, p, mp, mf, f, ff };

    inline DynamicLevel dynamicForVelocity (float velocity) noexcept
    {
        velocity = std::clamp (velocity, 0.0f, 1.0f);
        if (velocity < 0.20f) return DynamicLevel::pp;
        if (velocity < 0.35f) return DynamicLevel::p;
        if (velocity < 0.50f) return DynamicLevel::mp;
        if (velocity < 0.68f) return DynamicLevel::mf;
        if (velocity < 0.84f) return DynamicLevel::f;
        return DynamicLevel::ff;
    }

    inline const char* dynamicText (DynamicLevel level) noexcept
    {
        switch (level)
        {
            case DynamicLevel::pp: return "pp";
            case DynamicLevel::p:  return "p";
            case DynamicLevel::mp: return "mp";
            case DynamicLevel::mf: return "mf";
            case DynamicLevel::f:  return "f";
            case DynamicLevel::ff: return "ff";
        }
        return "mf";
    }

    struct DynamicCandidate
    {
        double startQuarter = 0.0;
        int staff = 0;
        float velocity = 0.8f;
        int overrideLevel = -1; // -1 derives from velocity; otherwise DynamicLevel
    };

    struct DynamicChange
    {
        double startQuarter = 0.0;
        int staff = 0;
        DynamicLevel level = DynamicLevel::mf;
        bool manual = false;
    };

    // Reduces note velocities/overrides to staff-level markings. Chords produce
    // one marking and repeated levels are suppressed until the dynamic changes.
    inline std::vector<DynamicChange> deriveDynamicChanges (
        std::vector<DynamicCandidate> candidates)
    {
        constexpr double epsilon = 1.0e-7;
        std::sort (candidates.begin(), candidates.end(), [] (const DynamicCandidate& a,
                                                              const DynamicCandidate& b)
        {
            if (a.staff != b.staff) return a.staff < b.staff;
            return a.startQuarter < b.startQuarter;
        });
        std::vector<DynamicChange> result;
        std::array<int, 2> previous { -1, -1 };
        size_t begin = 0;
        while (begin < candidates.size())
        {
            const auto staff = std::clamp (candidates[begin].staff, 0, 1);
            const double start = candidates[begin].startQuarter;
            size_t end = begin + 1;
            while (end < candidates.size()
                   && candidates[end].staff == candidates[begin].staff
                   && std::abs (candidates[end].startQuarter - start) <= epsilon)
                ++end;
            int level = -1;
            bool manual = false;
            for (size_t index = begin; index < end; ++index)
                if (candidates[index].overrideLevel >= 0)
                {
                    level = std::max (level,
                        std::clamp (candidates[index].overrideLevel, 0, 5));
                    manual = true;
                }
            if (! manual)
                for (size_t index = begin; index < end; ++index)
                    level = std::max (level, (int) dynamicForVelocity (
                        candidates[index].velocity));
            if (level != previous[(size_t) staff])
            {
                result.push_back ({ start, staff, (DynamicLevel) level, manual });
                previous[(size_t) staff] = level;
            }
            begin = end;
        }
        return result;
    }

    inline double measureQuarters (int numerator, int denominator) noexcept
    {
        return std::max (1, numerator) * 4.0 / (double) std::max (1, denominator);
    }

    inline double snappedQuarter (double quarter, double gridDivisor,
                                  bool floorToCell = false) noexcept
    {
        const double step = gridDivisor > 0.0 ? 1.0 / gridDivisor : 0.25;
        const double cells = std::max (0.0, quarter) / step;
        return (floorToCell ? std::floor (cells + 1.0e-9) : std::round (cells)) * step;
    }

    struct TimeSpan
    {
        double startQuarter = 0.0;
        double lengthQuarters = 0.0;
    };

    struct RhythmicFragment
    {
        double startQuarter = 0.0;
        double lengthQuarters = 0.0;
        Duration duration;
        int measureIndex = 0;
        bool tiedFromPrevious = false;
        bool tiedToNext = false;
        double beatQuarters = 1.0;
        double barStartQuarter = 0.0;
        double barEndQuarter = 4.0;
    };

    // Produces display-only notation fragments. The sounding interval is never
    // changed: fragments sum to the exact input length and merely expose
    // barline/off-beat boundaries that require ties in conventional notation.
    inline std::vector<RhythmicFragment> decomposeRhythm (
        double startQuarter, double lengthQuarters,
        int numerator, int denominator, size_t maxFragments = 4096)
    {
        std::vector<RhythmicFragment> result;
        if (! std::isfinite (startQuarter) || ! std::isfinite (lengthQuarters)
            || startQuarter < 0.0 || lengthQuarters <= 0.0 || maxFragments == 0)
            return result;

        constexpr double epsilon = 1.0e-8;
        const double measure = measureQuarters (numerator, denominator);
        const double beat = 4.0 / (double) std::max (1, denominator);
        std::vector<double> writableLengths {
            4.0, 3.0, 2.0, 1.5, 1.0, 0.75, 0.5, 0.375, 0.25, 0.1875, 0.125,
            beat * 2.0 / 3.0, beat / 3.0, beat / 5.0, beat / 7.0
        };
        std::sort (writableLengths.begin(), writableLengths.end(), std::greater<double>());
        const double endQuarter = startQuarter + lengthQuarters;
        if (! std::isfinite (endQuarter) || endQuarter <= startQuarter)
            return result;

        double cursor = startQuarter;
        while (cursor < endQuarter - epsilon && result.size() < maxFragments)
        {
            int measureIndex = (int) std::floor ((cursor + epsilon) / measure);
            measureIndex = std::max (0, measureIndex);
            const double measureStart = (double) measureIndex * measure;
            const double measureEnd = measureStart + measure;
            double boundary = std::min (endQuarter, measureEnd);

            // A note beginning between denominator beats is first carried only
            // to the next beat. Once aligned, dotted/base values may span beats.
            const double beatOffset = cursor - measureStart;
            const double beatPosition = beatOffset
                - std::floor ((beatOffset + epsilon) / beat) * beat;
            bool tupletAligned = false;
            const double remaining = endQuarter - cursor;
            for (const int count : { 3, 5, 7 })
            {
                const double unit = beat / (double) count;
                const double gridError = std::abs (beatPosition
                    - std::round (beatPosition / unit) * unit);
                if (gridError <= epsilon
                    && (std::abs (remaining - unit) <= epsilon
                        || (count == 3 && std::abs (remaining - unit * 2.0) <= epsilon)))
                    tupletAligned = true;
            }
            if (! tupletAligned && beatPosition > epsilon
                && beat - beatPosition > epsilon)
                boundary = std::min (boundary, cursor + beat - beatPosition);

            const double available = boundary - cursor;
            if (available <= epsilon)
            {
                cursor = boundary;
                continue;
            }

            double chosen = available;
            for (const double candidate : writableLengths)
                if (candidate <= available + epsilon)
                {
                    chosen = std::min (candidate, available);
                    break;
                }

            // Preserve tiny/non-grid remainders exactly instead of changing
            // playback timing merely to obtain a standard printed duration.
            if (endQuarter - (cursor + chosen) <= epsilon)
                chosen = endQuarter - cursor;

            result.push_back ({ cursor, chosen, classifyDuration (chosen), measureIndex });
            cursor += chosen;
        }

        // The bound is a safety valve, not permission to silently lose time.
        if (cursor < endQuarter - epsilon && ! result.empty())
        {
            auto& last = result.back();
            last.lengthQuarters += endQuarter - cursor;
            last.duration = classifyDuration (last.lengthQuarters);
        }

        for (size_t index = 0; index < result.size(); ++index)
        {
            result[index].tiedFromPrevious = index > 0;
            result[index].tiedToNext = index + 1 < result.size();
        }
        return result;
    }

    inline std::vector<RhythmicFragment> decomposeRhythmMapped (
        double startQuarter, double lengthQuarters,
        const music::TimeSignatureMap& meterMap, size_t maxFragments = 4096)
    {
        std::vector<RhythmicFragment> result;
        if (! std::isfinite (startQuarter) || ! std::isfinite (lengthQuarters)
            || startQuarter < 0.0 || lengthQuarters <= 0.0 || maxFragments == 0)
            return result;
        constexpr double epsilon = 1.0e-8;
        const double endQuarter = startQuarter + lengthQuarters;
        double cursor = startQuarter;
        while (cursor < endQuarter - epsilon && result.size() < maxFragments)
        {
            const auto signature = meterMap.atQuarter (cursor + epsilon);
            const double barStart = meterMap.barStartAtOrBefore (cursor + epsilon);
            double boundary = std::min (endQuarter,
                meterMap.nextBarAtOrAfter (cursor + epsilon));
            for (const auto& point : meterMap.points)
                if (point.quarter > cursor + epsilon)
                {
                    boundary = std::min (boundary, point.quarter);
                    break;
                }
            if (boundary <= cursor + epsilon) boundary = endQuarter;
            auto pieces = decomposeRhythm (cursor - barStart, boundary - cursor,
                                            signature.num, signature.den,
                                            maxFragments - result.size());
            const int barIndex = std::max (0,
                meterMap.toBarBeatAtQuarter (cursor + epsilon).bar - 1);
            const double beat = 4.0 / (double) signature.den;
            for (auto& piece : pieces)
            {
                piece.startQuarter += barStart;
                piece.measureIndex = barIndex;
                piece.beatQuarters = beat;
                piece.barStartQuarter = barStart;
                piece.barEndQuarter = boundary;
                result.push_back (piece);
            }
            cursor = boundary;
        }
        for (size_t index = 0; index < result.size(); ++index)
        {
            result[index].tiedFromPrevious = index > 0;
            result[index].tiedToNext = index + 1 < result.size();
        }
        return result;
    }

    // Returns rests for the union of sounding spans in [rangeStart, rangeEnd).
    // Overlapping notes never create duplicate rests. Rest fragments use the
    // same duration decomposition but intentionally never carry tie markers.
    inline std::vector<RhythmicFragment> deriveRestFragments (
        std::vector<TimeSpan> sounding, double rangeStart, double rangeEnd,
        int numerator, int denominator, size_t maxFragments = 4096)
    {
        std::vector<RhythmicFragment> result;
        if (! std::isfinite (rangeStart) || ! std::isfinite (rangeEnd)
            || rangeStart < 0.0 || rangeEnd <= rangeStart || maxFragments == 0)
            return result;

        std::vector<TimeSpan> clipped;
        clipped.reserve (sounding.size());
        for (const auto& span : sounding)
        {
            if (! std::isfinite (span.startQuarter) || ! std::isfinite (span.lengthQuarters)
                || span.lengthQuarters <= 0.0)
                continue;
            const double start = std::max (rangeStart, span.startQuarter);
            const double end = std::min (rangeEnd, span.startQuarter + span.lengthQuarters);
            if (end > start)
                clipped.push_back ({ start, end - start });
        }
        std::sort (clipped.begin(), clipped.end(), [] (const TimeSpan& a, const TimeSpan& b)
        {
            return a.startQuarter < b.startQuarter;
        });

        constexpr double epsilon = 1.0e-8;
        double cursor = rangeStart;
        const auto appendGap = [&] (double start, double end)
        {
            if (end <= start + epsilon || result.size() >= maxFragments)
                return;
            auto gap = decomposeRhythm (start, end - start, numerator, denominator,
                                        maxFragments - result.size());
            for (auto& fragment : gap)
            {
                fragment.tiedFromPrevious = false;
                fragment.tiedToNext = false;
                result.push_back (fragment);
            }
        };

        for (const auto& span : clipped)
        {
            appendGap (cursor, span.startQuarter);
            cursor = std::max (cursor, span.startQuarter + span.lengthQuarters);
            if (cursor >= rangeEnd - epsilon || result.size() >= maxFragments)
                break;
        }
        appendGap (cursor, rangeEnd);
        return result;
    }

    inline std::vector<RhythmicFragment> deriveRestFragmentsMapped (
        std::vector<TimeSpan> sounding, double rangeStart, double rangeEnd,
        const music::TimeSignatureMap& meterMap, size_t maxFragments = 4096)
    {
        std::vector<RhythmicFragment> result;
        if (! std::isfinite (rangeStart) || ! std::isfinite (rangeEnd)
            || rangeStart < 0.0 || rangeEnd <= rangeStart || maxFragments == 0)
            return result;
        std::sort (sounding.begin(), sounding.end(), [] (const TimeSpan& a, const TimeSpan& b)
        {
            return a.startQuarter < b.startQuarter;
        });
        constexpr double epsilon = 1.0e-8;
        double cursor = rangeStart;
        const auto append = [&] (double start, double end)
        {
            if (end <= start + epsilon || result.size() >= maxFragments) return;
            auto gap = decomposeRhythmMapped (start, end - start, meterMap,
                                               maxFragments - result.size());
            for (auto& fragment : gap)
            {
                fragment.tiedFromPrevious = false;
                fragment.tiedToNext = false;
                result.push_back (fragment);
            }
        };
        for (const auto& span : sounding)
        {
            if (! std::isfinite (span.startQuarter) || ! std::isfinite (span.lengthQuarters)
                || span.lengthQuarters <= 0.0)
                continue;
            const double rawEnd = span.startQuarter + span.lengthQuarters;
            if (rawEnd <= rangeStart + epsilon) continue;
            if (span.startQuarter >= rangeEnd - epsilon) break;
            const double start = std::clamp (span.startQuarter, rangeStart, rangeEnd);
            const double end = std::min (rangeEnd,
                rawEnd);
            append (cursor, start);
            if (end > start + epsilon)
                cursor = std::max (cursor, end);
            if (cursor >= rangeEnd - epsilon) break;
        }
        append (cursor, rangeEnd);
        return result;
    }

    struct EngravingEvent
    {
        double startQuarter = 0.0;
        double lengthQuarters = 0.0;
        int measureIndex = 0;
        int staff = 0;       // 0 treble, 1 bass
        int staffStep = 4;
        int flags = 0;
        int voice = 0;
        int voiceCount = 1;
        int requestedVoice = -1; // -1 auto; otherwise a persistent manual override
        double beatQuarters = 1.0;
        double barStartQuarter = 0.0;
        double barEndQuarter = 4.0;
        int accidental = 0;  // display accidental on this fragment (-1, 0, +1)
        int beamGroup = 0;   // positive manual group; zero keeps automatic beaming
    };

    struct VoiceAssignment
    {
        std::vector<int> voices;
        std::array<int, 2> voiceCounts { 0, 0 };
    };

    struct TupletAssignment
    {
        size_t eventIndex = 0;
        TupletMembership membership;
    };

    struct SlurAssignment
    {
        size_t eventIndex = 0;
        int group = 0;
    };

    struct SlurGroup
    {
        std::vector<size_t> members;
        int group = 0;
        int nestingLevel = 0;
        bool above = true;
    };

    struct TextCandidate
    {
        double startQuarter = 0.0;
        double endQuarter = 0.0;
        int staff = 0;
        bool above = false;
    };

    // Greedy interval partitioning gives text on each staff/side the nearest
    // available lane, while non-overlapping labels reuse the same lane.
    inline std::vector<int> assignTextCollisionLanes (
        const std::vector<TextCandidate>& candidates, int maxLanes = 8)
    {
        std::vector<int> lanes (candidates.size(), 0);
        maxLanes = std::max (1, maxLanes);
        constexpr double epsilon = 1.0e-7;
        for (int staff = 0; staff < 2; ++staff)
            for (const bool above : { false, true })
            {
                std::vector<size_t> order;
                for (size_t index = 0; index < candidates.size(); ++index)
                    if (candidates[index].staff == staff
                        && candidates[index].above == above
                        && candidates[index].endQuarter > candidates[index].startQuarter)
                        order.push_back (index);
                std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
                {
                    return candidates[a].startQuarter < candidates[b].startQuarter;
                });
                std::vector<double> laneEnds;
                for (const auto index : order)
                {
                    int lane = 0;
                    for (; lane < (int) laneEnds.size(); ++lane)
                        if (laneEnds[(size_t) lane]
                            <= candidates[index].startQuarter + epsilon)
                            break;
                    if (lane == (int) laneEnds.size()
                        && (int) laneEnds.size() < maxLanes)
                        laneEnds.push_back (-std::numeric_limits<double>::infinity());
                    lane = std::min (lane, maxLanes - 1);
                    lanes[index] = lane;
                    laneEnds[(size_t) lane] = std::max (
                        laneEnds[(size_t) lane], candidates[index].endQuarter);
                }
            }
        return lanes;
    }

    // Greedy interval partitioning produces stable independent lines on each
    // staff. Exact-time chord tones are assigned together; simultaneous groups
    // with different ends are ordered from the higher line downward.
    inline VoiceAssignment assignVoices (const std::vector<EngravingEvent>& events,
                                         int maxVoicesPerStaff = 16)
    {
        VoiceAssignment result;
        result.voices.assign (events.size(), 0);
        maxVoicesPerStaff = std::max (1, maxVoicesPerStaff);
        static constexpr double epsilon = 1.0e-7;

        for (int staff = 0; staff < 2; ++staff)
        {
            std::vector<size_t> order;
            for (size_t index = 0; index < events.size(); ++index)
                if (events[index].staff == staff && events[index].lengthQuarters > 0.0)
                    order.push_back (index);
            std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
            {
                const auto& left = events[a];
                const auto& right = events[b];
                if (std::abs (left.startQuarter - right.startQuarter) > epsilon)
                    return left.startQuarter < right.startQuarter;
                return left.staffStep > right.staffStep;
            });

            std::vector<double> voiceEnds;
            size_t onsetBegin = 0;
            while (onsetBegin < order.size())
            {
                const double onset = events[order[onsetBegin]].startQuarter;
                size_t onsetEnd = onsetBegin + 1;
                while (onsetEnd < order.size()
                       && std::abs (events[order[onsetEnd]].startQuarter - onset) <= epsilon)
                    ++onsetEnd;

                struct ChordGroup
                {
                    double end = 0.0;
                    double averageStep = 0.0;
                    int requestedVoice = -1;
                    std::vector<size_t> members;
                };
                std::vector<ChordGroup> chords;
                for (size_t cursor = onsetBegin; cursor < onsetEnd; ++cursor)
                {
                    const auto index = order[cursor];
                    const double end = events[index].startQuarter
                                     + events[index].lengthQuarters;
                    const int requested = events[index].requestedVoice >= 0
                        ? std::min (events[index].requestedVoice, maxVoicesPerStaff - 1) : -1;
                    auto chord = std::find_if (chords.begin(), chords.end(), [end, requested] (const ChordGroup& item)
                    {
                        return std::abs (item.end - end) <= epsilon
                            && item.requestedVoice == requested;
                    });
                    if (chord == chords.end())
                    {
                        chords.push_back ({ end, (double) events[index].staffStep,
                                            requested, { index } });
                    }
                    else
                    {
                        chord->averageStep = (chord->averageStep * (double) chord->members.size()
                            + (double) events[index].staffStep)
                            / (double) (chord->members.size() + 1);
                        chord->members.push_back (index);
                    }
                }
                std::sort (chords.begin(), chords.end(), [] (const ChordGroup& a, const ChordGroup& b)
                {
                    const bool aManual = a.requestedVoice >= 0;
                    const bool bManual = b.requestedVoice >= 0;
                    if (aManual != bManual) return aManual;
                    if (aManual && a.requestedVoice != b.requestedVoice)
                        return a.requestedVoice < b.requestedVoice;
                    return a.averageStep > b.averageStep;
                });

                for (const auto& chord : chords)
                {
                    int voice = chord.requestedVoice;
                    if (voice >= 0 && (int) voiceEnds.size() <= voice)
                        voiceEnds.resize ((size_t) voice + 1,
                                          -std::numeric_limits<double>::infinity());
                    if (voice < 0)
                        for (int candidate = 0; candidate < (int) voiceEnds.size(); ++candidate)
                            if (voiceEnds[(size_t) candidate] <= onset + epsilon)
                            {
                                voice = candidate;
                                break;
                            }
                    if (voice < 0 && (int) voiceEnds.size() < maxVoicesPerStaff)
                    {
                        voice = (int) voiceEnds.size();
                        voiceEnds.push_back (onset);
                    }
                    if (voice < 0)
                        voice = (int) std::distance (voiceEnds.begin(),
                            std::min_element (voiceEnds.begin(), voiceEnds.end()));
                    voiceEnds[(size_t) voice] = std::max (voiceEnds[(size_t) voice], chord.end);
                    for (const auto member : chord.members) result.voices[member] = voice;
                }
                onsetBegin = onsetEnd;
            }
            result.voiceCounts[(size_t) staff] = (int) voiceEnds.size();
        }
        return result;
    }

    // Offsets alternating noteheads in unisons/seconds so dense chords remain
    // legible. Direction follows the voice stem convention used by rendering.
    inline std::vector<float> chordCollisionOffsets (
        const std::vector<EngravingEvent>& events, float headShift = 7.0f)
    {
        std::vector<float> offsets (events.size(), 0.0f);
        constexpr double epsilon = 1.0e-7;
        std::vector<size_t> order (events.size());
        for (size_t index = 0; index < events.size(); ++index) order[index] = index;
        std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            const auto& left = events[a];
            const auto& right = events[b];
            if (left.staff != right.staff) return left.staff < right.staff;
            if (left.voice != right.voice) return left.voice < right.voice;
            if (std::abs (left.startQuarter - right.startQuarter) > epsilon)
                return left.startQuarter < right.startQuarter;
            return left.staffStep < right.staffStep;
        });

        size_t begin = 0;
        while (begin < order.size())
        {
            const auto& seed = events[order[begin]];
            size_t end = begin + 1;
            while (end < order.size())
            {
                const auto& next = events[order[end]];
                if (next.staff != seed.staff || next.voice != seed.voice
                    || std::abs (next.startQuarter - seed.startQuarter) > epsilon)
                    break;
                ++end;
            }
            double stepTotal = 0.0;
            int voiceCount = 1;
            for (size_t cursor = begin; cursor < end; ++cursor)
            {
                stepTotal += events[order[cursor]].staffStep;
                voiceCount = std::max (voiceCount, events[order[cursor]].voiceCount);
            }
            const bool stemsUp = voiceCount > 1 ? seed.voice % 2 == 0
                : stepTotal / (double) (end - begin) < 4.0;

            size_t clusterBegin = begin;
            while (clusterBegin < end)
            {
                size_t clusterEnd = clusterBegin + 1;
                while (clusterEnd < end
                       && events[order[clusterEnd]].staffStep
                            - events[order[clusterEnd - 1]].staffStep <= 1)
                    ++clusterEnd;
                if (clusterEnd - clusterBegin > 1)
                {
                    if (stemsUp)
                    {
                        for (size_t reverse = clusterEnd, rankFromTop = 0;
                             reverse-- > clusterBegin; ++rankFromTop)
                            if (rankFromTop % 2 == 0) offsets[order[reverse]] = headShift;
                    }
                    else
                    {
                        for (size_t forward = clusterBegin, rankFromBottom = 0;
                             forward < clusterEnd; ++forward, ++rankFromBottom)
                            if (rankFromBottom % 2 == 0) offsets[order[forward]] = -headShift;
                    }
                }
                clusterBegin = clusterEnd;
            }
            begin = end;
        }
        return offsets;
    }

    // Places simultaneous accidentals into compact leftward columns. Symbols
    // separated by fewer than four staff steps cannot share a column without
    // touching; distant symbols stay in the nearest column to the noteheads.
    inline std::vector<float> accidentalCollisionOffsets (
        const std::vector<EngravingEvent>& events, float columnWidth = 8.0f)
    {
        std::vector<float> offsets (events.size(), 0.0f);
        constexpr double epsilon = 1.0e-7;
        std::vector<size_t> order;
        for (size_t index = 0; index < events.size(); ++index)
            if (events[index].accidental != 0)
                order.push_back (index);
        std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            const auto& left = events[a];
            const auto& right = events[b];
            if (left.staff != right.staff) return left.staff < right.staff;
            if (std::abs (left.startQuarter - right.startQuarter) > epsilon)
                return left.startQuarter < right.startQuarter;
            return left.staffStep > right.staffStep;
        });

        size_t begin = 0;
        while (begin < order.size())
        {
            const auto& seed = events[order[begin]];
            size_t end = begin + 1;
            while (end < order.size())
            {
                const auto& next = events[order[end]];
                if (next.staff != seed.staff
                    || std::abs (next.startQuarter - seed.startQuarter) > epsilon)
                    break;
                ++end;
            }
            std::vector<std::vector<int>> columns;
            for (size_t cursor = begin; cursor < end; ++cursor)
            {
                const auto index = order[cursor];
                int column = 0;
                for (; column < (int) columns.size(); ++column)
                {
                    bool clear = true;
                    for (const int step : columns[(size_t) column])
                        if (std::abs (step - events[index].staffStep) < 4)
                        {
                            clear = false;
                            break;
                        }
                    if (clear) break;
                }
                if (column == (int) columns.size()) columns.emplace_back();
                columns[(size_t) column].push_back (events[index].staffStep);
                offsets[index] = -(float) column * columnWidth;
            }
            begin = end;
        }
        return offsets;
    }

    struct TupletGroup
    {
        std::vector<size_t> members;
        Duration writtenDuration;
        int number = 3;
        int inTimeOf = 2;
        double spanQuarters = 1.0;
        int nestingLevel = 0;
        bool manual = false;
        bool forceBracket = false;
        int manualGroup = 0;
    };

    struct BeamGroup
    {
        std::vector<size_t> members;
        bool stemsUp = true;
        int maxFlags = 1;
        bool crossStaff = false;
    };

    // Explicit groups are independent of bar/beat detection. Membership is
    // attached to note identities by the editor, allowing a group to cross a
    // barline and allowing one event to participate in multiple nested groups.
    inline std::vector<TupletGroup> buildManualTuplets (
        const std::vector<EngravingEvent>& events,
        const std::vector<TupletAssignment>& assignments)
    {
        struct Working
        {
            TupletGroup group;
            int id = 0;
            double start = std::numeric_limits<double>::max();
            double end = -std::numeric_limits<double>::max();
        };
        std::vector<Working> working;
        for (const auto& assignment : assignments)
        {
            if (assignment.eventIndex >= events.size()
                || ! validTupletMembership (assignment.membership))
                continue;
            auto item = std::find_if (working.begin(), working.end(), [&] (const Working& candidate)
            {
                return candidate.id == assignment.membership.group;
            });
            if (item == working.end())
            {
                Working next;
                next.id = assignment.membership.group;
                next.group.number = assignment.membership.number;
                next.group.inTimeOf = assignment.membership.inTimeOf;
                next.group.manual = true;
                next.group.forceBracket = true;
                next.group.manualGroup = assignment.membership.group;
                working.push_back (next);
                item = std::prev (working.end());
            }
            if (item->group.number != assignment.membership.number
                || item->group.inTimeOf != assignment.membership.inTimeOf)
                continue; // malformed conflicting copies cannot redefine a group
            if (std::find (item->group.members.begin(), item->group.members.end(),
                           assignment.eventIndex) == item->group.members.end())
                item->group.members.push_back (assignment.eventIndex);
            const auto& event = events[assignment.eventIndex];
            item->start = std::min (item->start, event.startQuarter);
            item->end = std::max (item->end,
                event.startQuarter + event.lengthQuarters);
        }

        constexpr double epsilon = 1.0e-7;
        working.erase (std::remove_if (working.begin(), working.end(), [&] (Working& item)
        {
            std::sort (item.group.members.begin(), item.group.members.end(), [&] (size_t a, size_t b)
            {
                if (std::abs (events[a].startQuarter - events[b].startQuarter) > epsilon)
                    return events[a].startQuarter < events[b].startQuarter;
                return events[a].staffStep < events[b].staffStep;
            });
            int distinctOnsets = 0;
            double previous = -std::numeric_limits<double>::max();
            for (const auto index : item.group.members)
                if (std::abs (events[index].startQuarter - previous) > epsilon)
                {
                    ++distinctOnsets;
                    previous = events[index].startQuarter;
                }
            if (distinctOnsets != item.group.number || item.end <= item.start + epsilon)
                return true;
            item.group.spanQuarters = item.end - item.start;
            item.group.writtenDuration = classifyDuration (
                item.group.spanQuarters / (double) item.group.inTimeOf);
            return false;
        }), working.end());

        // Inner groups sit nearest the notes; each containing outer group moves
        // one bracket lane farther away, producing stable nested labels.
        for (auto& outer : working)
        {
            int contained = 0;
            for (const auto& inner : working)
                if (outer.id != inner.id
                    && inner.start >= outer.start - epsilon
                    && inner.end <= outer.end + epsilon
                    && (inner.start > outer.start + epsilon
                        || inner.end < outer.end - epsilon))
                    ++contained;
            outer.group.nestingLevel = contained;
        }

        std::sort (working.begin(), working.end(), [] (const Working& a, const Working& b)
        {
            if (a.group.nestingLevel != b.group.nestingLevel)
                return a.group.nestingLevel < b.group.nestingLevel;
            return a.start < b.start;
        });
        std::vector<TupletGroup> result;
        result.reserve (working.size());
        for (auto& item : working) result.push_back (std::move (item.group));
        return result;
    }

    inline std::vector<SlurGroup> buildSlurGroups (
        const std::vector<EngravingEvent>& events,
        const std::vector<SlurAssignment>& assignments)
    {
        struct Working
        {
            SlurGroup group;
            double start = std::numeric_limits<double>::max();
            double end = -std::numeric_limits<double>::max();
            double stepTotal = 0.0;
            int voiceCount = 1;
            int voice = 0;
        };
        std::vector<Working> working;
        for (const auto& assignment : assignments)
        {
            if (assignment.group <= 0 || assignment.eventIndex >= events.size()) continue;
            auto item = std::find_if (working.begin(), working.end(), [&] (const Working& candidate)
            {
                return candidate.group.group == assignment.group;
            });
            if (item == working.end())
            {
                Working next;
                next.group.group = assignment.group;
                working.push_back (next);
                item = std::prev (working.end());
            }
            if (std::find (item->group.members.begin(), item->group.members.end(),
                           assignment.eventIndex) != item->group.members.end())
                continue;
            item->group.members.push_back (assignment.eventIndex);
            const auto& event = events[assignment.eventIndex];
            item->start = std::min (item->start, event.startQuarter);
            item->end = std::max (item->end, event.startQuarter + event.lengthQuarters);
            item->stepTotal += event.staffStep;
            item->voiceCount = std::max (item->voiceCount, event.voiceCount);
            item->voice = event.voice;
        }
        constexpr double epsilon = 1.0e-7;
        working.erase (std::remove_if (working.begin(), working.end(), [&] (Working& item)
        {
            std::sort (item.group.members.begin(), item.group.members.end(), [&] (size_t a, size_t b)
            {
                if (std::abs (events[a].startQuarter - events[b].startQuarter) > epsilon)
                    return events[a].startQuarter < events[b].startQuarter;
                return events[a].staffStep < events[b].staffStep;
            });
            int distinctOnsets = 0;
            double previous = -std::numeric_limits<double>::max();
            for (const auto index : item.group.members)
                if (std::abs (events[index].startQuarter - previous) > epsilon)
                {
                    ++distinctOnsets;
                    previous = events[index].startQuarter;
                }
            if (distinctOnsets < 2 || item.end <= item.start + epsilon) return true;
            item.group.above = item.voiceCount > 1 ? item.voice % 2 != 0
                : item.stepTotal / (double) item.group.members.size() >= 4.0;
            return false;
        }), working.end());

        for (auto& outer : working)
        {
            int contained = 0;
            for (const auto& inner : working)
                if (outer.group.group != inner.group.group
                    && inner.start >= outer.start - epsilon
                    && inner.end <= outer.end + epsilon
                    && (inner.start > outer.start + epsilon
                        || inner.end < outer.end - epsilon))
                    ++contained;
            outer.group.nestingLevel = contained;
        }
        std::sort (working.begin(), working.end(), [] (const Working& a, const Working& b)
        {
            if (a.group.nestingLevel != b.group.nestingLevel)
                return a.group.nestingLevel < b.group.nestingLevel;
            return a.start < b.start;
        });
        std::vector<SlurGroup> result;
        result.reserve (working.size());
        for (auto& item : working) result.push_back (std::move (item.group));
        return result;
    }

    // Recognises common 3:2, 5:4 and 7:4 groups. Triplets may span one or two
    // denominator beats; chord tones at every onset remain part of one group.
    inline std::vector<TupletGroup> detectTuplets (
        const std::vector<EngravingEvent>& events, int numerator, int denominator)
    {
        std::vector<TupletGroup> result;
        if (events.empty()) return result;
        constexpr double epsilon = 1.0e-6;
        const double fallbackMeasure = measureQuarters (numerator, denominator);
        const double fallbackBeat = 4.0 / (double) std::max (1, denominator);

        std::vector<size_t> order (events.size());
        for (size_t index = 0; index < events.size(); ++index) order[index] = index;
        std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            const auto& left = events[a];
            const auto& right = events[b];
            if (left.staff != right.staff) return left.staff < right.staff;
            if (left.voice != right.voice) return left.voice < right.voice;
            if (left.measureIndex != right.measureIndex)
                return left.measureIndex < right.measureIndex;
            if (std::abs (left.startQuarter - right.startQuarter) > epsilon)
                return left.startQuarter < right.startQuarter;
            return left.staffStep < right.staffStep;
        });

        struct Pattern { int number = 3, inTimeOf = 2, beatSpan = 1; };
        static constexpr std::array<Pattern, 4> patterns {
            Pattern { 3, 2, 2 }, Pattern { 7, 4, 1 },
            Pattern { 5, 4, 1 }, Pattern { 3, 2, 1 }
        };
        for (size_t seedPosition = 0; seedPosition < order.size(); ++seedPosition)
        {
            const auto seedIndex = order[seedPosition];
            const auto& seed = events[seedIndex];
            if (seedPosition > 0)
            {
                const auto& previous = events[order[seedPosition - 1]];
                if (previous.staff == seed.staff && previous.voice == seed.voice
                    && previous.measureIndex == seed.measureIndex
                    && std::abs (previous.startQuarter - seed.startQuarter) <= epsilon)
                    continue; // only the first chord tone evaluates this onset
            }
            const double beat = seed.beatQuarters > 0.0
                ? seed.beatQuarters : fallbackBeat;
            const double measureStart = seed.barEndQuarter > seed.barStartQuarter
                ? seed.barStartQuarter : (double) seed.measureIndex * fallbackMeasure;
            const double measureEnd = seed.barEndQuarter > seed.barStartQuarter
                ? seed.barEndQuarter : measureStart + fallbackMeasure;
            const double beatOffset = (seed.startQuarter - measureStart) / beat;
            const int beatIndex = (int) std::round (beatOffset);
            if (std::abs (beatOffset - (double) beatIndex) > epsilon) continue;

            for (const auto pattern : patterns)
            {
                if (pattern.beatSpan == 2 && beatIndex % 2 != 0) continue;
                const double span = beat * (double) pattern.beatSpan;
                const double groupStart = measureStart + (double) beatIndex * beat;
                if (groupStart + span > measureEnd + epsilon) continue;
                const double performed = span / (double) pattern.number;
                std::vector<bool> found ((size_t) pattern.number, false);
                TupletGroup group;
                group.number = pattern.number;
                group.inTimeOf = pattern.inTimeOf;
                group.spanQuarters = span;
                group.writtenDuration = classifyDuration (
                    span / (double) pattern.inTimeOf);

                for (size_t cursor = seedPosition; cursor < order.size(); ++cursor)
                {
                    const auto index = order[cursor];
                    const auto& event = events[index];
                    if (event.staff != seed.staff || event.voice != seed.voice
                        || event.measureIndex != seed.measureIndex
                        || event.startQuarter >= groupStart + span - epsilon)
                        break;
                    if (std::abs (event.lengthQuarters - performed) > epsilon) continue;
                    for (int position = 0; position < pattern.number; ++position)
                    {
                        const double expected = groupStart
                            + (double) position * performed;
                        if (std::abs (event.startQuarter - expected) <= epsilon)
                        {
                            found[(size_t) position] = true;
                            group.members.push_back (index);
                            break;
                        }
                    }
                }
                if (std::all_of (found.begin(), found.end(), [] (bool value) { return value; }))
                {
                    result.push_back (std::move (group));
                    break;
                }
            }
        }
        return result;
    }

    inline std::vector<TupletGroup> detectBeatTriplets (
        const std::vector<EngravingEvent>& events, int numerator, int denominator)
    {
        const double beat = 4.0 / (double) std::max (1, denominator);
        auto groups = detectTuplets (events, numerator, denominator);
        groups.erase (std::remove_if (groups.begin(), groups.end(), [beat] (const TupletGroup& group)
        {
            return group.number != 3 || std::abs (group.spanQuarters - beat) > 1.0e-6;
        }), groups.end());
        return groups;
    }

    // Groups adjacent flagged events inside one denominator beat. Gaps break a
    // group, while simultaneous chord tones share the same beam run.
    inline std::vector<BeamGroup> groupBeams (
        const std::vector<EngravingEvent>& events, int numerator, int denominator)
    {
        std::vector<BeamGroup> result;
        if (events.empty()) return result;
        constexpr double epsilon = 1.0e-6;
        const double fallbackMeasure = measureQuarters (numerator, denominator);
        const double fallbackBeat = 4.0 / (double) std::max (1, denominator);
        std::vector<bool> manuallyGrouped (events.size(), false);

        // A manual group may cross the grand staff, but remains scoped to one
        // measure so copied phrases can never draw a beam across the song.
        for (size_t seedIndex = 0; seedIndex < events.size(); ++seedIndex)
        {
            const auto& seed = events[seedIndex];
            if (seed.beamGroup <= 0 || manuallyGrouped[seedIndex]) continue;
            std::vector<size_t> members;
            int maxFlags = 1, firstStaff = -1;
            bool crossStaff = false;
            double stepTotal = 0.0;
            int voiceCount = 1;
            for (size_t index = seedIndex; index < events.size(); ++index)
            {
                const auto& event = events[index];
                if (event.beamGroup != seed.beamGroup
                    || event.measureIndex != seed.measureIndex || event.flags <= 0)
                    continue;
                members.push_back (index);
                maxFlags = std::max (maxFlags, event.flags);
                stepTotal += event.staffStep;
                voiceCount = std::max (voiceCount, event.voiceCount);
                if (firstStaff < 0) firstStaff = event.staff;
                else if (event.staff != firstStaff) crossStaff = true;
            }
            std::sort (members.begin(), members.end(), [&] (size_t a, size_t b)
            {
                if (std::abs (events[a].startQuarter - events[b].startQuarter) > epsilon)
                    return events[a].startQuarter < events[b].startQuarter;
                return events[a].staffStep < events[b].staffStep;
            });
            int distinctOnsets = 0;
            double lastStart = -std::numeric_limits<double>::max();
            for (const auto index : members)
                if (std::abs (events[index].startQuarter - lastStart) > epsilon)
                {
                    ++distinctOnsets;
                    lastStart = events[index].startQuarter;
                }
            if (distinctOnsets < 2) continue;
            const bool stemsUp = voiceCount > 1 ? seed.voice % 2 == 0
                : stepTotal / (double) members.size() < 4.0;
            result.push_back ({ members, stemsUp, maxFlags, crossStaff });
            for (const auto index : members) manuallyGrouped[index] = true;
        }

        std::vector<size_t> order;
        order.reserve (events.size());
        for (size_t index = 0; index < events.size(); ++index)
            if (events[index].flags > 0 && ! manuallyGrouped[index])
                order.push_back (index);
        std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            const auto& left = events[a];
            const auto& right = events[b];
            if (left.staff != right.staff) return left.staff < right.staff;
            if (left.voice != right.voice) return left.voice < right.voice;
            if (left.measureIndex != right.measureIndex)
                return left.measureIndex < right.measureIndex;
            if (std::abs (left.startQuarter - right.startQuarter) > epsilon)
                return left.startQuarter < right.startQuarter;
            return left.staffStep < right.staffStep;
        });

        std::vector<size_t> pending;
        std::array<bool, 2> multipleVoices { false, false };
        for (const auto& event : events)
            if (event.staff >= 0 && event.staff < 2)
            {
                multipleVoices[(size_t) event.staff] = multipleVoices[(size_t) event.staff]
                    || event.voiceCount > 1 || event.voice > 0;
            }
        int pendingStaff = -1, pendingVoice = -1, pendingMeasure = -1, pendingBeat = -1;
        double soundingEnd = -1.0;
        const auto flush = [&] ()
        {
            if (pending.empty()) return;
            int distinctOnsets = 0;
            double lastStart = -std::numeric_limits<double>::max();
            double stepTotal = 0.0;
            int maxFlags = 1;
            for (const auto index : pending)
            {
                if (std::abs (events[index].startQuarter - lastStart) > epsilon)
                {
                    ++distinctOnsets;
                    lastStart = events[index].startQuarter;
                }
                stepTotal += events[index].staffStep;
                maxFlags = std::max (maxFlags, events[index].flags);
            }
            if (distinctOnsets >= 2)
                result.push_back ({ pending,
                    multipleVoices[(size_t) pendingStaff]
                        ? pendingVoice % 2 == 0
                        : stepTotal / (double) pending.size() < 4.0,
                    maxFlags });
            pending.clear();
        };

        for (const auto index : order)
        {
            const auto& event = events[index];
            const double beat = event.beatQuarters > 0.0
                ? event.beatQuarters : fallbackBeat;
            const double measureStart = event.barEndQuarter > event.barStartQuarter
                ? event.barStartQuarter : (double) event.measureIndex * fallbackMeasure;
            const int beatIndex = std::max (0, (int) std::floor (
                (event.startQuarter - measureStart + epsilon) / beat));
            const bool newBucket = event.staff != pendingStaff || event.voice != pendingVoice
                || event.measureIndex != pendingMeasure || beatIndex != pendingBeat;
            const bool followsGap = ! pending.empty()
                && event.startQuarter > soundingEnd + epsilon;
            if (newBucket || followsGap) flush();
            if (pending.empty())
            {
                pendingStaff = event.staff;
                pendingVoice = event.voice;
                pendingMeasure = event.measureIndex;
                pendingBeat = beatIndex;
                soundingEnd = event.startQuarter + event.lengthQuarters;
            }
            pending.push_back (index);
            soundingEnd = std::max (soundingEnd,
                event.startQuarter + event.lengthQuarters);
        }
        flush();
        return result;
    }
}
