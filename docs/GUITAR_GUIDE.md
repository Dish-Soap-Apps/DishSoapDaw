# Dish Soap Guitar

Dish Soap Guitar is a modeled, clean electric-guitar instrument. Put Dish Soap
Amp or another processor after it when you want pedals, gain, cabinet tone, or
room sound. It is a synthetic instrument with broad pickup and body profiles,
not a sampled or measured replica of a named guitar.

## MIDI range and tuning

Choose tuning in the editor before programming the lowest notes. A tuning
changes string range and fret allocation; it does not transpose existing MIDI.

| Tuning | Open strings, low to high | Lowest MIDI note |
| --- | --- | --- |
| Standard | E–A–D–G–B–E | 40, E2 |
| Drop D | D–A–D–G–B–E | 38, D2 |
| Half Step Down | E♭–A♭–D♭–G♭–B♭–E♭ | 39, E♭2 |
| D Standard | D–G–C–F–A–D | 38, D2 |
| Drop C | C–G–C–F–A–D | 36, C2 |
| Drop B | B–F♯–B–E–G♯–C♯ | 35, B1 |
| Baritone B | B–E–A–D–F♯–B | 35, B1 |
| Drop A | A–E–A–D–F♯–B | 33, A1 |

DAWs do not all use the same octave labels, so MIDI note numbers are the most
reliable reference. Low-tuning choices are stored through a compatibility
parameter so older project and automation data keeps its original meaning.

## Articulation and performance

- **Direct** and **Strum** change how notes are assigned and started.
- **Chug** forces palm muting; use the articulation keyswitches when a part needs
  explicit open/muted transitions.
- **Brightness**, Mod Wheel, and pressure can shape a held note. Palm pressure
  and position also respond while a note rings.
- **Pickup** moves the modeled string-sensing position. **Colour** controls that
  position-dependent response.
- **Pickup Voice** offers Classic, Humbucker, and Single Coil tone profiles.
  These are intentionally generic rather than branded hardware emulations.
- **Double** adds a second independently excited string bank. **Double Feel**
  introduces bounded timing, velocity, pick-position, and hardness variation;
  zero retains the more fixed double behavior. Performances remain deterministic
  for repeatable playback and offline renders.
- **Width** sets stereo spread. At zero, the settled signal is centered mono.
- **Body**, **Body Size**, **Material**, and **Sympathetic Coupling** shape the
  resonant model. Changes are smoothed so live edits and automation do not hard
  switch the resonators.
- **Release** controls string damping. Body and sympathetic tails can continue
  after the direct string has begun releasing.

Repeated picks crossfade briefly into the new excitation, and continuous level,
width, double, pickup, body, and coupling changes are smoothed. Panic/CC120
clears both string banks and resonant state.

## Factory programs

The factory library includes clean, muted, lead, doubled, harmonic, and
low-tuned starting points. Programs 20–35 are:

| Program | Intended starting point |
| --- | --- |
| Drop C: Precision Chugs | Single-take, short, hard-picked rhythm |
| Drop C: Twin Gallops | Tight doubles with restrained variation |
| Drop C: Loose Groove | Less palm pressure and a longer muted note |
| Drop B: Machine Rhythm | Very tight, low-variation doubles |
| Drop B: Open Wall | Unmuted doubled power chords |
| Baritone B: Heavy Hands | Medium-pressure low rhythm |
| Drop A: Modern Pulse | Low-A attack and tight palm contact |
| Drop A: Slow Crusher | Looser, longer low-A mutes |
| Humbucker: Singing Lead | Centered lead with legato and bends |
| Humbucker: Neck Velvet | Softer neck-position clean tone |
| Single Coil: Glass Arpeggio | Brighter sustained picking |
| Single Coil: Dry Funk | Short, lightly muted notes |
| Single Coil: Airy Strum | Gentle strums with varied doubles |
| Double: Human Rhythm | Open rhythm with stronger take variation |
| Baritone B: Midnight Clean | Low-range clean picking |
| Texture: Twin Harmonics | Spread, independently picked harmonics |

Loading a factory program restores its saved tuning and parameters. Load the
starting program first, then change tuning and other controls before saving a
custom host preset or project.

## Building a guitar chain

For tight rhythm, begin with a Chug or Rhythm program, choose the tuning, and
place Amp after Guitar. In Amp, try **Metal: Iron Rhythm** for balance,
**Metal: Dry Djent** for abrupt stops, or **Metal: Open Chord Wall** for longer
decay. Use less drive than you might expect, adjust Tightness before distortion,
and level-match changes before deciding which sound is better. See the
[Amp guide](AMP_METAL_RIG_GUIDE.md) for the gate, pedalboard, cabinet, and user-IR
workflow.

## Compatibility and limits

Existing parameter IDs and original program indices are retained. Newer
parameters are appended and restore to safe defaults when an older state does
not contain them. Synthesis corrections can still make a recalled sound differ
slightly from an early development build.

Regression tests cover tuning, MIDI lifecycle, deterministic rendering,
callback-size invariance, parameter smoothing, dense MIDI, preset/state recall,
headroom, and Guitar-to-Amp bounds across representative sample rates. That does
not establish equivalence to a real guitar, guarantee every setting is
artifact-free, or replace hands-on listening with real musical parts.
