# MusicXML interchange

Dish Soap's Score view exchanges uncompressed MusicXML 4.0 partwise documents
(`.musicxml` or `.xml`). The Score menu can export the open MIDI clip, replace
its notes from the first part in a document, or merge that part at the playhead.

## Preserved now

- MIDI pitch using MusicXML step / alter / octave spelling
- exact note starts and sounding durations at 960 divisions per quarter note
- simultaneous chords and independently overlapping polyphonic voices
- explicit rests and voice backups
- notes crossing measures, split and rejoined with playback and notation ties
- MIDI velocity through the note dynamics attribute
- MIDI channels 1–16 through score-instrument / midi-instrument assignments
- score title, initial tempo, and one simple time signature as interchange metadata

Import is clip-scoped: the project's existing tempo and meter maps are retained.
Every file is parsed and validated in full before one undoable replace or merge
transaction starts, so a rejected document cannot partially clear a MIDI Source.

## Safety bounds

- 16 MiB maximum XML input
- 10,000 measures
- 500,000 resulting MIDI notes
- 1–16,383 divisions per quarter note
- MIDI pitches 0–127 and channels 1–16

## Remaining compatibility work

Compressed `.mxl`, timewise scores, multiple imported parts, meter changes inside
one clip, composite meters, grace notes, tuplets, microtonal alterations, unpitched
percussion, lyrics, articulations/dynamics markings, and page-layout metadata are
not imported yet. These features are rejected or ignored rather than guessed.
Print/PDF and richer engraving remain separate notation-roadmap checkpoints.
