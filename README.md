# Dish Soap DAW

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="design/brand/ReadmeLockupDark.png">
    <img src="design/brand/ReadmeLockupLight.png" alt="Dish Soap DAW" width="520">
  </picture>
</p>

A free, open-source digital audio workstation for recording, arranging, editing
and mixing audio and MIDI, with 59 instruments and effects of its own. Built with
C++17 and [JUCE 8](https://juce.com). [AGPLv3](LICENSE).

> [!WARNING]
> **Early alpha.** Dish Soap has been tested on **Linux** and **macOS**. It is
> also built for **Windows**, but has **not been tested there** yet. It still
> needs testing with **real MIDI hardware** and **audio input devices**
> (recording from interfaces and microphones). Expect rough edges and bugs, and
> please [tell us about them](#contact-and-feedback). Work on copies of anything
> important, keep backups, and start with your playback volume low.

![Arrange view: drums, bass, lead and chord tracks looping in the timeline](docs/images/arrange.png)

## What Dish Soap is

Dish Soap is a complete, local-first music studio: everything happens on your
computer, with no account and no online service. It aims to be approachable for
someone making their first song without taking away the routing, editing and
plug-in depth an experienced producer expects.

It comes as two apps:

- **Dish Soap**, the DAW: a timeline for arranging, a mixer, MIDI and audio
  editors, and a clip grid called the Dumpster.
- **Dish Soap Audio**, a separate editor for detailed work on a single audio
  file: trimming, cleanup, a spectral view and batch processing.

The interface is built for large, clear controls: everything you press is at
least 36 px at 100% scale, and every action has a visible button or menu, so
nothing depends on a right-click, double-click or modifier key. The layout is
designed to carry over to touch screens, which have not been tested yet.

## Features

<table>
  <tr>
    <td><img src="docs/images/mixer.png" alt="Mixer with four channel strips and the master strip"></td>
    <td><img src="docs/images/piano-roll.png" alt="Piano roll editing a melody"></td>
  </tr>
</table>

**Recording and arranging**
- Multitrack audio and MIDI recording, with take lanes for keeping several takes.
- A timeline with clips, loop, markers, tempo and time-signature changes, and a
  chord track.
- A selection bar for clips, notes and time ranges, with Edit, Split, Duplicate,
  Mute and Delete where you can see them.
- The Dumpster: a grid of clips and scenes for trying ideas and launching parts
  live. Clips can be independent copies or linked so they change together.
- Ableton Link to keep tempo with other apps and devices.

**MIDI editing**
- Piano roll, drum grid and score views of the same clip.
- Snap, quantize, scales, step input, and chord, melody and arpeggio generators.
- Per-note velocity, probability, ratchets and play conditions, and MPE
  expression.
- MusicXML import and export.

**Audio editing**
- A clip editor with fades, gain and warp markers.
- Chop to samples: cut a loop into slices for a sampler or drum pads.
- A vocal pitch editor for monophonic vocals.

**Mixing**
- A mixer with sends, buses and returns, flexible routing and plug-in delay
  compensation.
- Automation lanes with Read, Touch, Latch, Write and Trim modes.
- A master strip with its own EQ, compressor and limiter, loudness (LUFS) and
  true-peak meters, and a monitor section (mono, dim, left and right, speaker
  and reference switching).

**Plug-ins and projects**
- Hosts VST3 and CLAP plug-ins, and Audio Units on macOS. Plug-ins can run in a
  separate process so a crash does not take the project down.
- Autosave and crash recovery, project backups and versions, and help finding
  missing media.
- Export the mix or stems as WAV, FLAC or Ogg Vorbis.
- Undo and redo across every project edit.
- Several colour themes, including a high-contrast one, and an interface scale
  setting.

**Agent access** (off by default)
- Lets an AI agent or other MCP tool on your computer read the project, measure
  the mix and make edits you can undo. Saving and exporting still wait for you.
  Linux and macOS only for now. See [Agent access](docs/AGENT_ACCESS.md).

## Bundled plug-ins

Dish Soap includes 20 instruments, 35 effects and 4 MIDI effects. Each has its
own editor, with displays that show what it is doing to the sound. They are
built as VST3 plug-ins, so other hosts that load VST3 can use them too.

<table>
  <tr>
    <td><img src="docs/images/wavetable.png" alt="WaveTable synth editor"></td>
    <td><img src="docs/images/glitch.png" alt="Glitch step-grid editor"></td>
  </tr>
  <tr>
    <td colspan="2"><img src="docs/images/master-eq.png" alt="The master EQ showing the spectrum of the mix" width="520"></td>
  </tr>
</table>

### Instruments

**Synths**

| Plug-in | What it is |
| --- | --- |
| SubSynth | Two-oscillator subtractive synth with sub, noise, filter, glide and LFOs, for bass, leads and pads. |
| WaveTable | Wavetable synth with morphing tables, unison, filter envelope and LFOs. |
| Bass | Monophonic bass synth with sub oscillator, legato glide, filter envelope, growl and pluck. |
| Circuit | Circuit-bent synth with sag, jitter, data rot, wave folding and feedback. |
| Operator Arcade | Six-operator FM synth with free routing, mutation and built-in effects. |
| Soap Bubbles | Four-layer morphing pad synth with drift, shimmer and a diffuse reverb. |
| Wire Choir | String-machine ensemble with registers, brass, ensemble chorus and three circuit voicings. |
| Drone Machine | Four-engine drone that plays while notes are held and fades after them. |

**Keys, organs and modelled instruments**

| Plug-in | What it is |
| --- | --- |
| Keys | Six-operator FM electric pianos, bells, mallets and basses, plus a drawbar organ engine. |
| Organ | Tonewheel organ with nine drawbars, percussion, key click, vibrato and rotary speaker. |
| Electric Garden | Modelled electric piano (tine, reed, clav) with amp, tremolo, chorus and room. |
| Guitar | Modelled electric guitar with strum, chug, chord and tuning modes. |
| Breath Engine | Modelled winds (flute, clarinet, sax, brass) with breath, reed, growl and vibrato. |
| Cabinet of Things | Modelled struck and plucked objects: kalimba, marimba, handpan, bell, harp and more. |
| Ghost Choir | Formant choir and whisper synth with vowel motion and section size. |

**Samplers and drums**

| Plug-in | What it is |
| --- | --- |
| Sampler | Multi-zone sampler with filter, LFOs, looping and a granular mode. |
| Particle Sampler | Granular sampler played from MIDI; can record its own source. |
| DrumMachine | 16-pad sample drum machine with choke groups and reverb and delay sends. |
| Beats | 16-pad groovebox with a step sequencer and factory grooves. |
| DrumSynth | Synthesized 808/909-style kit: kick, snare, hats, toms, clap and rim. |

### Effects

**Dynamics**

| Plug-in | What it is |
| --- | --- |
| Compressor | Compressor with knee, lookahead, sidechain and a display of level in, out and reduction. |
| Multiband | Three-band compressor with adjustable crossovers. |
| Limiter | Lookahead true-peak limiter. |
| Gate | Noise gate and downward expander with hold, lookahead and sidechain. |
| Duck | Ducking by sidechain, tempo-synced pumping or a 16-step pattern. See the [Duck guide](docs/DUCK_GUIDE.md). |
| Transient | Shapes attack and sustain separately. |
| De-esser | Tames harsh sibilance in a tunable band. |

**EQ, filters and analysis**

| Plug-in | What it is |
| --- | --- |
| EQ | Five-band parametric and dynamic EQ with high and low pass and mid/side. |
| Filter Lab | Morphing resonant filter with envelope follower, LFO, step sequencer and comb. |
| Imager | Three-band stereo width with a mono fold. |
| Spectrogram | A scrolling spectrogram; passes audio through unchanged. |

**Reverb and delay**

| Plug-in | What it is |
| --- | --- |
| Reverb | Algorithmic reverb with pre-delay, size, damping, modulation and freeze. |
| Convolution | Convolution reverb; loads your own impulse responses. |
| Spring Tank | Spring reverb with tank models, drip and a crash trigger. |
| Delay | Stereo echo with up to four taps. |
| Ping-Pong | Tempo-synced delay that bounces between left and right. |
| Tape Delay | Tape echo with wow, flutter, drive, hiss and up to three heads. |

**Modulation**

| Plug-in | What it is |
| --- | --- |
| Chorus | Multi-voice chorus with chorus, flanger and vibrato modes. |
| Flanger | Flanger with BBD, tape, jet and through-zero models. |
| Phaser | Phaser with 2 to 12 stages. |
| Tremolo | Tremolo or auto-pan with tempo sync. |
| Rotary | Rotary speaker with horn and drum, brake, chorale and tremolo speeds. |
| Ring Mod | Ring modulator and frequency shifter. |

**Character and saturation**

| Plug-in | What it is |
| --- | --- |
| Distortion | Oversampled distortion with soft, hard, fold and sine shapes. |
| BitCrush | Bit-depth and sample-rate crusher with filter and noise. |
| Tape Machine | Tape saturation, head bump, wow, flutter, hiss and dropouts. |
| Amp | Guitar rig: pedals, preamp, tone stack, power amp, cabinet, mic and room. |
| Radio | Radio and comms sounds: AM, FM, CB, walkie-talkie, shortwave and intercom. |

**Creative**

| Plug-in | What it is |
| --- | --- |
| Glitch | Step grid of stutter, reverse, scatter, tape stop, repitch, crush and more, stacked per step. |
| Granulator | Sprays grains from recent input, with freeze, pitch and reverse. |
| Spectral Melt | Spectral blur, freeze, shifting and cross synthesis. |
| Resonator | Tuned string, tube, plate and bell resonances excited by the input. |
| Vocoder | Vocoder with a built-in synth carrier played from MIDI, or a sidechain. |
| Harmonizer | Adds up to four pitch-shifted harmony voices. |
| Looper | Tempo-synced 1 to 8 bar looper with overdub, undo, reverse and half speed. |

### MIDI effects

| Plug-in | What it is |
| --- | --- |
| Arp | Arpeggiator with octaves, swing, euclidean rhythms, ratchets and hold. |
| Chord | Turns each note into a chord, with inversion, spread and strum. |
| Note Filter | Filters notes by range, velocity and channel, transposes, and keeps notes in a scale. |
| Humanize | Reshapes velocity and adds small timing and velocity changes. |

## Download

Published builds for Linux, macOS and Windows are on
[GitHub Releases](https://github.com/Dish-Soap-Apps/DishSoapDaw/releases), each
with notes on what changed. If there isn't one for your system yet, you can
build Dish Soap from source as described below.

| Your computer | Download |
| --- | --- |
| Linux, x86_64 (glibc 2.35 or newer, such as Ubuntu 22.04) | the `.AppImage`, or the Linux `.tar.gz` |
| macOS 11 or newer, Apple silicon or Intel | the macOS `.zip` |
| Windows 10 or 11, 64-bit (not tested yet) | the Windows `.zip` |

Each download holds both apps and every bundled plug-in. The **AppImage** is a
single file. Unpack the others into a new folder and **keep everything in it
together**, because Dish Soap finds its plug-ins in the `VST3` folder beside it.

- **Linux:** make the AppImage executable and run it. Add `--dishsoap-audio` to
  open Dish Soap Audio instead. It needs FUSE (`fusermount`, from the `fuse3`
  package on most distributions). Without FUSE, use the `.tar.gz`, or run the
  AppImage with `--appimage-extract` and start `squashfs-root/AppRun`.

  ```sh
  chmod +x DishSoap-*-Linux-x86_64.AppImage
  ./DishSoap-*-Linux-x86_64.AppImage
  ```

- **macOS and Windows:** the downloads are not signed, so your system will warn
  about them the first time. The steps for opening them are in each release's
  notes. Windows uses its own audio system; ASIO drivers are not supported yet.

When it first opens, choose your audio device in Settings and let the plug-in
scan finish.

## Build from source

Requirements: **CMake 3.24 or newer**, Git, a C++17 compiler, and Python 3.10+ for
repository validation scripts. CMake downloads pinned dependencies on the first
configure, so an internet connection is required then.

- **macOS:** Xcode or the Xcode Command Line Tools. The configured deployment
  target is macOS 11.0; a build targets the architecture of its toolchain unless
  you explicitly configure otherwise.
- **Windows:** Visual Studio 2022 with the Desktop development with C++ workload.
- **Ubuntu/Debian:** install the development dependencies below. Other Linux
  distributions need equivalent packages.

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake git python3 \
  libasound2-dev libjack-jackd2-dev \
  libx11-dev libxext-dev libxrandr-dev libxinerama-dev \
  libxcursor-dev libxcomposite-dev libxrender-dev \
  libgtk-3-dev libfreetype-dev libfontconfig1-dev \
  libgl1-mesa-dev libcurl4-openssl-dev xvfb
```

Clone and build the apps, bundled VST3 plugins, and tests:

```sh
git clone https://github.com/Dish-Soap-Apps/DishSoapDaw.git
cd DishSoapDaw
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target DishSoapDistribution DishSoapTests --parallel
ctest --test-dir build --build-config Release --output-on-failure
```

On a headless Linux machine, prefix the `ctest` command with `xvfb-run -a`.
Use a smaller `--parallel` job count if your machine runs out of memory.

Build outputs use JUCE's layout, for example
`build/src/app/DishSoapApp_artefacts/Release/` and
`build/src/audio/DishSoapAudio_artefacts/Release/`. Each plugin's VST3 bundle is
under `build/src/plugins/<Target>_artefacts/Release/VST3/`.

For Debug builds, use `Debug` for both the build type and configuration.
An all-target build also creates the standalone plugin apps and developer tools.
Building does **not** install or overwrite plugins in your personal plugin folder;
that requires explicitly enabling `DISHSOAP_COPY_PLUGINS_AFTER_BUILD`.

### Package a build

After the Release build and tests above:

```sh
cmake --build build --config Release --target DishSoapHostedSessionSmoke
cmake --build build --config Release --target DishSoapStartupSmoke
python3 scripts/verify_visual_baseline.py
cpack --config build/CPackConfig.cmake -C Release -B build/packages
```

On headless Linux, prefix both smoke commands with `xvfb-run -a`.
Packages contain both apps, scanner/worker helpers, bundled VST3 plugins, and
the license and third-party notices. See [RELEASE.md](RELEASE.md) for how packages are
checked and how releases are made on all three systems.

## Repository guide

| Path | Contents |
| --- | --- |
| `src/app/` | DAW engine, project model, plugin hosting, and interface |
| `src/audio/` | Standalone audio editor |
| `src/plugins/` | Bundled instruments, MIDI processors, and effects |
| `src/shared/` | Shared DSP and utilities |
| `tests/` | Regression tests, licensed fixtures, and visual baselines |
| `docs/` | Architecture, release/testing guides, and feature documentation |
| `cmake/`, `packaging/`, `scripts/` | Build, packaging, and validation tools |

Use the [documentation index](docs/README.md) to find current guides. Read
[ARCHITECTURE.md](docs/ARCHITECTURE.md) for the project model and audio-thread
rules, and [CONTRIBUTING.md](CONTRIBUTING.md) before proposing changes.

## Contact and feedback

Maintained by **[EpicureofCrayons](https://github.com/EpicureofCrayons)**.

- **Bugs:** in Dish Soap, choose **Help > Report a bug**. It opens the
  [bug-report form](https://github.com/Dish-Soap-Apps/DishSoapDaw/issues/new?template=bug_report.yml) with your version
  and system details filled in.
- **Questions, ideas and feedback:** **Help > Send feedback**, or
  [Discussions](https://github.com/Dish-Soap-Apps/DishSoapDaw/discussions).

Nothing is sent from the app. Remove private recordings, credentials and personal
paths from anything you attach.

See [SUPPORT.md](SUPPORT.md) for help and [SECURITY.md](SECURITY.md) for security
reports. Please follow the [code of conduct](CODE_OF_CONDUCT.md).

## License and third-party material

Dish Soap DAW is licensed under the **GNU Affero General Public License,
version 3**. See [LICENSE](LICENSE) for the full terms.

Dependencies, bundled fonts, and test recordings retain their own copyright and
license notices. The maintained [third-party inventory](THIRD_PARTY_NOTICES.md)
records the versions and content included in release products. Font notices are
in `src/app/ui/theme/fonts/`; test recording sources and terms are documented in
[tests/fixtures/vocal-pitch/ATTRIBUTION.md](tests/fixtures/vocal-pitch/ATTRIBUTION.md).

VST is a registered trademark of Steinberg Media Technologies GmbH. Ableton and
Ableton Link are trademarks of Ableton AG. Audio Units and macOS are trademarks of
Apple Inc., registered in the U.S. and other countries. Linux is the registered
trademark of Linus Torvalds in the U.S. and other countries. Windows is a
trademark of the Microsoft group of companies. Other names may be trademarks of
their respective owners. Dish Soap is an independent project and is not
affiliated with or endorsed by these companies.
