# Dish Soap Duck

Duck is a zero-latency, stereo-linked gain effect with three modes. It uses the
same violet/cyan studio interface as the other Dish Soap plugins and ships as
VST3 and Standalone. Start at a low monitoring volume and compare at matched levels.

## External sidechain

1. Insert Duck on the track you want to turn down, after its instrument if applicable.
2. Choose **Kick Sidechain**, or set Mode to **External** and Detector input to
   **External sidechain**.
3. In Dish Soap's Devices panel, click **SC** on Duck's row and select the key
   track. At narrow panel widths use **… → External sidechain**. The chosen track
   also appears in the row's name. In another DAW use that host's sidechain routing.
4. Play the project and lower Threshold until the gain-reduction display responds.
   Tune Ratio, Knee, Attack, Hold, Release and Max duck to the material.

Source selection belongs to the host, not the VST3: plugins cannot enumerate
another DAW's tracks themselves. Dish Soap saves the route in its project and
supports undo; Duck saves its controls and pattern in plugin state. Key sources
are post-fader/pan, so changing or muting the source changes the detector feed.
Feedback-producing routes are unavailable. Dish Soap currently offers external
key routing on track inserts, not its master inserts.

**Main input** deliberately uses the audible input as the detector instead.
With External sidechain selected, a missing or silent key does **not** silently
switch to the main signal. A disabled bus displays **NO KEY**; a connected silent
bus displays a low key level. The key is never mixed into the audible output.
Mono and stereo keys are supported independently of mono/stereo main audio.
Both main channels receive the same gain to preserve stereo balance.

Key high-pass filters only the detector; 20 Hz is off. Threshold, Ratio and Knee are
used only in External mode. Max duck caps attenuation rather than setting makeup
gain. This is a peak-detecting compressor/ducker, not a true-peak limiter.

## Auto duck

Choose **Auto**, select **Host transport**, and press Play. Each interval triggers
one dip, aligned to the host's musical beat position. Intervals include 1/16,
1/8 and 1/4, plus longer, shorter, dotted (`.`) and triplet (`T`) values.

Attack moves from unity to Max duck, Hold stays down, and Release returns to
unity. Rhythmic attack/release curves have smooth raised-cosine endpoints. When
the requested shape is longer than the interval, all three segments are shortened
proportionally to fit; this avoids chopping a recovery at the next step.

Host transport follows supplied tempo and beat position, including seeks and
loops. Rhythmic ducking releases when the host stops. **Manual tempo** instead
free-runs at Manual BPM, even while the host is stopped. Without host timing
(including Standalone), the internal clock supplies the fallback; the status
display distinguishes full host timing from manual/fallback timing. Manual phase
starts when processing is prepared/reset, not when Play is pressed.

## Pattern

Choose **Pattern**, the step grid, and a length from **1 to 16**. The two rows
play in order, 1–8 then 9–16. Each numbered button toggles a step between off and
full strength; its slider or editable percentage sets partial strength.

Zero percent skips a step. A 50% step applies half of Max duck **in dB** (for
example 6 dB with Max duck at 12 dB). Each step uses the same fitted shape as Auto.
The cyan outline shows the current step, including skipped steps. Steps beyond
the selected length are inactive but keep their values if you extend it again.
The cycle is anchored to host beat zero and repeats every `length × step grid`;
it is not restarted at each bar or loop boundary.

All 16 amounts, length, timing, mode and other controls support host automation
and save/reopen. The live envelope/history and manual clock phase are transient,
not part of a saved preset. Factory programs reset the whole pattern and all
controls, so results do not depend on which preset you used previously.

## Mix, bypass and metering

- Mix blends the dry signal with the ducked signal. Output trim follows the blend.
  Keep Output at 0 dB for level-matched comparisons.
- Bypass smoothly returns to untrimmed dry audio; the clock continues underneath.
- The gain-reduction number and scrolling history show effective attenuation after
  Mix and bypass, before Output trim. Key level is the detector level, not output level.
- Gain transitions are smoothed, including automation, mode changes and seeks.
  The processor adds no lookahead latency. Attack controls onset; it cannot remove
  a transient before the external key arrives.

## Listening and release checks

Try sustained bass/pad under a kick, speech over music, slow swells, fast sixteenth
pumping, partial-depth patterns and odd lengths. Check clicks on low bass,
stereo stability, changing tempo, short loops, seeking, bypass, automation,
offline export and save/close/reopen. Compare offline and live timing using the
same host clock. A click-free gain curve cannot guarantee every aggressive
setting will sound transparent on every source.

The automated `DuckProcessorTests` target exercises DSP, real VST3 sidechain
hosting, timing, state/presets, unusual callback sizes and editor bounds. Run it
with the project's CTest suite. Optional editor snapshots use `[duck-preview]`.
These checks do not replace listening, long-session CPU checks, or validation
in third-party DAWs and on each release platform.
