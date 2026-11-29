# Amp: metal rigs and cabinet workflow

## Start here

Choose **Metal: Iron Rhythm** for a balanced rhythm starting point, **Metal: Dry Djent** for abrupt
stops, or **Metal: Open Chord Wall** for longer chord decay. These are complete settings for the amp,
pedalboard, gate and modeled cabinet, not extra distortion plugins that require another amp.

For real guitar, use a clean instrument/DI input and avoid clipping the interface. Start with Input
Trim at zero, pick firmly, and adjust the input level consistently before comparing rigs. The amp's
input readout is after its trim; lowering plugin trim cannot repair clipping already recorded by the
interface. Factory matching used the project's deterministic Guitar instrument, not your pickups.

For tightly muted metal:

- **Tightness** reduces lows before the preamp distorts. Increase it when low strings sound loose;
  reduce it when the result gets thin. It is not a post-amp bass EQ.
- The front **Overdrive** uses very little Amount and some Level lift in most new rhythm rigs. More
  Drive/overdrive Amount is not automatically heavier; excessive saturation can flatten the attack.
- Use **Tight Metal** gate mode. Set Gate high enough to close on pickup noise but low enough to
  retain soft notes. Short Hold/Release gives abrupt stops; longer Release preserves sustained leads.
  Gate at −80 dB disables gating. The Natural mode retains the earlier expander behavior.
- **Bass/Resonance** shape fullness after distortion; **Mid/Presence** help articulation. Use Cabinet
  High Cut for unwanted top-end fizz and Low Cut for rumble, then compare in the mix with bass/drums.
- **Sag** adds give/compression; lower settings are a useful starting point for fast rhythm. Master
  and Power shape the modeled power stage. Final Level and Cabinet Level change loudness without
  forcing more preamp distortion.

## New factory rigs

| Programs (zero-based) | Role |
| --- | --- |
| 32 Iron Rhythm / 33 Drop C Precision | Balanced metal rhythm / tighter low-string attack |
| 34 Seven String / 35 Baritone Grind | Lower-tuned rhythm variants with different mid and high-cut contours |
| 36 Thrash Bite / 37 Progressive Cut | Brighter bite / forward mids for dense arrangements |
| 38 Blackened Edge / 39 Death Mid Punch | More upper-edge texture / focused midrange weight |
| 40 Dry Djent / 41 Open Chord Wall | Short gating / more open chord sustain |
| 42 Fluid Lead / 43 Sludge Weight | Loop-delay lead / fuzzier, slower low-end response |
| 44 Pedal Platform / 45 Glass Chorus | Cleaner foundation / spacious chorus clean |
| 46 Dynamic Crunch / 47 Bass Pick Attack | Touch-sensitive crunch / driven picked-bass starting point |

Names describe intended voicings; selecting “Seven String” does not retune a guitar or synthesize
extra strings. Existing programs 0–31 remain in place. Save custom sounds through the host's normal
user-preset workflow; every parameter and the loaded cabinet audio travels with the state.

## Pedalboard

Four slots can each use compressor, boost, overdrive, distortion, fuzz, wah, chorus, phaser or delay.
Front slots process in slot order before the preamp; loop slots process in slot order between the
preamp/tone section and power stage. Moving a slot moves its saved settings and bypass state.

Use the footswitch to bypass a populated slot without deleting its settings. Mix=0 is a true dry
bypass, including the pedal's Level control. The generic Amount/Tone controls change meaning by
model: chorus/phaser Tone controls rate; wah Amount sweeps its frequency; delay Amount changes time
and Tone changes feedback/color. These are compact original models, not component-matched versions
of commercial pedals. Continuous controls are smoothed; changing pedal model/routing is a topology
change and should still be checked for musical transitions when automated.

The gate suppresses noise before the effects loop, so loop delay tails can continue after a stop.
Footswitch bypass itself does not promise spillover of the bypassed pedal.

## Real cabinet impulse responses

**Load Cab IR** accepts mono/stereo WAV, AIFF or FLAC, 8–192 kHz, up to one second. Imported responses
are gain-bounded and silent/non-finite inputs are rejected without replacing the working cabinet.
The response is decoded off the audio thread, installed through a bounded handoff and stored inside
project/preset state as float audio. Loading very many IRs without processing any audio can fill the
handoff queue; an error asks you to let playback process a block before retrying.

Selecting **User IR** substitutes that response for the modeled cabinet branch. Cabinet Low/High Cut
and Cabinet Level still apply. Cabinet/Mic/second Mic Blend describe the **modeled** branch; they do
not move microphones inside a captured IR. Second Mic Blend interpolates its selected kernel toward
the next modeled mic kernel, while the selected mic's main filter contour remains in place. Room is
the independent short post-cabinet reflection. With no loaded IR, the modeled cabinet is the fallback.

Use Cabinet Level to match different responses before judging tone. The graph is a modeled tone
contour, not an analyzer of your IR or a full nonlinear transfer measurement. No captured third-party
IR files are distributed with the app; import content you have permission to use.

## Listening material and limits

`GuitarAmpAuditionRender --metal-showcase` writes a 38.75-second file under
`build/auditions/guitar-amp-qa/amp-metal-rigs-showcase.wav`: three seconds of the same synthetic
Guitar chug passage per metal rig, separated by 0.25 seconds, in program order 32–43. It is useful for
consistent A/B comparisons, not evidence from a real guitar/amp shootout.

Audio safety, recall and level matching are regression-tested. Whether this replaces your real amp
still depends on the guitar/DI, cabinet choice, interface latency and listening/playing assessment.
