#pragma once

#include <array>

namespace dishsoap::dsp
{
    // Root-triggered chord shapes for the guitar.
    //
    // These are intervals in PITCH, not fret shapes. That distinction matters:
    // a fixed fret shape moved to a drop tuning sounds different notes, which
    // would silently transpose parts a user had already written. Holding the
    // intervals fixed means retuning changes only where the fretboard voicer
    // puts its fingers, never what you hear.
    //
    // Index order is the "chord" parameter's choice order and must not be
    // reordered: saved projects store the normalized choice, so moving an entry
    // would rewrite what an existing part plays.
    enum GuitarChordShape
    {
        guitarChordOff = 0,
        guitarChordPower5,
        guitarChordPower5Octave,
        guitarChordMajor,
        guitarChordMinor,
        guitarChordSus2,
        guitarChordSus4,
        guitarChordShapeCount
    };

    inline constexpr int maxGuitarChordTones = 4;

    struct GuitarChordShapeIntervals
    {
        std::array<int, maxGuitarChordTones> semitones {};
        int count = 0;
    };

    inline constexpr GuitarChordShapeIntervals guitarChordIntervals (int shape) noexcept
    {
        switch (shape)
        {
            // Two notes only: a real power chord is root + fifth, and adding a
            // third would stop it being one.
            case guitarChordPower5:       return { { 0, 7, 0, 0 }, 2 };
            case guitarChordPower5Octave: return { { 0, 7, 12, 0 }, 3 };
            // Triads carry the octave so they spread across enough strings to
            // read as a guitar chord rather than a stack of three pitches.
            case guitarChordMajor:        return { { 0, 4, 7, 12 }, 4 };
            case guitarChordMinor:        return { { 0, 3, 7, 12 }, 4 };
            case guitarChordSus2:         return { { 0, 2, 7, 12 }, 4 };
            case guitarChordSus4:         return { { 0, 5, 7, 12 }, 4 };
            default:                      return { { 0, 0, 0, 0 }, 0 };
        }
    }

    // Writes the chord tones for `rootNote` into `out`, returning how many were
    // written. Tones past MIDI 127 are dropped rather than wrapped - wrapping
    // would sound a note nobody asked for, in the wrong octave.
    //
    // Shape 0 (off) writes just the root, so callers can use this unconditionally
    // and get unchanged single-note behaviour.
    inline int expandGuitarChord (int rootNote, int shape,
                                  int* out, int maxOut) noexcept
    {
        if (out == nullptr || maxOut <= 0 || rootNote < 0 || rootNote > 127)
            return 0;

        const auto intervals = guitarChordIntervals (shape);
        if (intervals.count <= 0)
        {
            out[0] = rootNote;
            return 1;
        }

        int written = 0;
        for (int i = 0; i < intervals.count && written < maxOut; ++i)
        {
            const int note = rootNote + intervals.semitones[(std::size_t) i];
            if (note < 0 || note > 127)
                continue;
            bool duplicate = false;
            for (int j = 0; j < written; ++j)
                duplicate = duplicate || out[j] == note;
            if (! duplicate)
                out[written++] = note;
        }
        return written;
    }
}
