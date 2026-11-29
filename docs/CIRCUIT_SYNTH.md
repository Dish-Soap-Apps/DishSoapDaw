# Dish Soap Circuit

Dish Soap Circuit is a polyphonic synthesiser whose failure modes are part of the instrument. It is
not an unrestricted modular host: users can reach musically useful internal points without creating
an unbounded graph or moving DSP allocation onto the audio thread.

## Instrument surface

- Two band-limited oscillators with waveform selection, detune and crossfade.
- Resonant low-pass filter with a shared amplitude/filter contour.
- Six direct bend controls: Voltage Sag, Clock Jitter, Data Rot, Loose Contact, Feedback and Wave Fold.
  Voltage Sag darkens and softens the voice; when sag rises under a held note the pitch droops and
  then recovers over about half a second, so a sagging patch still plays at the written pitch.
- Eight stable `Mystery` macro parameters, available to host automation and MIDI learn.
- Eight routing slots. Each selects a source, destination and bipolar amount. Reusing a source lets
  one Mystery knob control several internals at once.
- Additional LFO, Velocity, deterministic Random Voltage, Mod Wheel, Pressure and MPE Timbre sources.
- Rewire for a completely new routing board, Mutate for a partial sound/routing mutation, one-level
  mutation Undo, and a latchable Short performance state.

The editor is drawn entirely with JUCE vectors and takes its visual language from a worn 1970s
electronic instrument: a cream-painted metal faceplate, Bakelite knobs, stamped legends, case screws,
aged brass traces, a green circuit board and a phosphor cathode-ray display. Its live scope and signal
pulses are fed through atomics; the message thread never asks the audio thread for an allocation or
lock. The controls have explicit titles and descriptions, and the colour-coded routes retain
numbered/text labels so colour is never the sole cue. The scalable vector construction keeps the
period styling sharp at different host display sizes without depending on bitmap assets.

## Presets and recall

Every synthesis control, bend control, macro and route is an APVTS parameter. The ordinary bundled
plugin state therefore contains the whole patch. Factory programs, project save/reload, host state,
automation and Dish Soap's `.dishsoappreset` save/load path all use the same representation. A random
patch becomes deterministic state as soon as Rewire or Mutate finishes; the runtime Random Voltage
source is deterministically seeded for repeatable note playback.

The production bank contains 32 programs across toy, bass, lead, keys, pluck, pad, motion and
sound-design roles.

## Pro-quality pass

- The oscillator, feedback, quantisation and wave-fold path renders at 2x the host sample rate before
  averaging into the filter/output path, reducing the strongest nonlinear imaging.
- Route destinations use short per-voice smoothing, preserving deliberate contact faults while
  avoiding parameter zippering during automation and macro performance.
- Polyphony is expanded to twelve voices. Each note receives deterministic equal-power stereo spread,
  controlled by a state-backed Stereo Width parameter.
- Mod Wheel, channel/poly pressure and CC74/MPE timbre are first-class routing sources.
- Factory levels are intentionally conservative before the final transparent safety limiter.

## Safety contract

- Feedback is bounded below unity and its state is clamped.
- Pitch and oscillator rates are clamped to valid ranges.
- Contact loss is smoothed rather than hard-switched.
- Every voice has a DC blocker after the bend network.
- Non-finite samples reset the affected voice path to silence.
- The final plugin bus uses the shared transparent soft limiter.

These protections constrain level and numerical behaviour, not timbre; the Short state can still
sound deliberately unstable.

## Focused validation

`CircuitProcessorTests` exercises all 32 factory programs, checks finite and bounded output sample by
sample, verifies complete macro/route/Short state round trips, proves an assigned Mystery knob changes
audio, checks seeded mutation ranges and Undo, verifies deterministic stereo spread and pressure
routing, and stresses a twelve-note chord at 96 kHz with maximum Feedback/Fold/Contact/Short settings.
