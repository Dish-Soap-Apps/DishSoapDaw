# Vocal-pitch validation fixture attribution

The six WAV files in `nsynth/` are unmodified excerpts from the **NSynth test set**, published by
Google Inc. under the [Creative Commons Attribution 4.0 International
license](https://creativecommons.org/licenses/by/4.0/).

- Dataset page and license: https://magenta.tensorflow.org/datasets/nsynth
- Original archive: http://download.magenta.tensorflow.org/datasets/nsynth/nsynth-test.jsonwav.tar.gz
- Dataset authors: Jesse Engel, Cinjon Resnick, Adam Roberts, Sander Dieleman, Douglas Eck,
  Karen Simonyan, and Mohammad Norouzi
- Paper: *Neural Audio Synthesis of Musical Notes with WaveNet Autoencoders* (2017)
- Files selected: `vocal_acoustic_000` at MIDI pitches 50, 57, 60, 64, 67, and 70

The fixture audio is redistributed unchanged. Filenames retain the dataset's instrument, source, MIDI
pitch, and velocity identifiers. The local `manifest.json` adds only Dish Soap's validation interval and
does not replace the original dataset metadata.

NSynth supplies exact pitch, source, and family labels and states that each note is held for the first
three seconds of its four-second file. This subset is therefore suitable for a first real-recording pitch
and sustained-note segmentation baseline. It contains only one acoustic-vocal instrument and does **not**
cover the breathy, raspy, creaky, doubled, or varied-singer acceptance matrix required before the editor UI.

## VocalSet technique-demo excerpts

The six files in `vocalset-demo/` come from the official Northwestern University Interactive Audio Lab
[VocalSet technique demo](https://interactiveaudiolab.github.io/demos/vocalset). The demo embeds the first
approximately five seconds of labelled VocalSet recordings. VocalSet is published under CC BY 4.0 by Julia
Wilkins, Prem Seetharaman, Alison Wahl, and Bryan Pardo.

- Dataset record and license: https://zenodo.org/records/1442513
- Official technique demo: https://interactiveaudiolab.github.io/demos/vocalset
- Paper: *VocalSet: A Singing Voice Dataset* (ISMIR 2018)
- Singer: `f2`
- Retained labels: straight, vibrato, breathy, vocal fry, belt, and spoken

Dish Soap extracted the six labelled MP3 payloads embedded by the official demo and transcoded them to
mono 44.1 kHz, 24-bit PCM WAV without trimming or signal processing. The local names are shortened; exact
original filenames, transformation notes, and hashes are retained in `manifest.json`. These fixtures are
for technique stress-testing and listening comparisons. They do not supply independent exact-pitch or note-
boundary truth and therefore are never included in the objective pitch-accuracy totals.

## VocalSet lossless multi-singer subset

The original 16-bit/44.1 kHz WAV files in `vocalset-lossless/audio/` are unmodified selections from
`VocalSet11.zip`, version 1.1 of the official CC BY 4.0 VocalSet archive. The archive's verified MD5 is
`0c09396242f946e7111ad7d8fc649b81`. This subset retains six singers across straight, vibrato, breathy,
belt, spoken, and vocal-fry material.

Five matching CSV files in `vocalset-lossless/annotations/` are unmodified `extended 1/with file header`
selections from **Annotated-VocalSet**, published under CC BY 4.0 by Behnam Faghih and Joseph Timoney. The
annotation archive's verified MD5 is `f4324592f5edebcb9e572c01531ac63b`. These files provide rest, pitched
sound, and voiced transition intervals plus ground-truth MIDI notes. Vocal fry is not included in the
published annotation categories, so its lossless fixture remains stress/listening material only.

- VocalSet record: https://zenodo.org/records/1442513
- Annotated-VocalSet record: https://zenodo.org/records/7061507
- Annotation paper: *Annotated-VocalSet: A Singing Voice Dataset* (Applied Sciences 2022, 12, 9257)

Per-file SHA-256 values are stored alongside the paths in `manifest.json`. No selected lossless audio or
annotation was trimmed, transcoded, normalized, or otherwise modified.
