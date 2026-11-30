# Dish Soap DAW roadmap

Dish Soap is preparing its first public alpha, with downloads for Linux, macOS
and Windows. This roadmap describes intended outcomes, not a promise of dates or
a complete implementation log. Shipped changes belong in
[CHANGELOG.md](CHANGELOG.md), durable technical decisions in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), and detailed work in GitHub issues.

It is read through and brought up to date for every release.

**Last reviewed for:** 0.1.0

## Product contract

- **Intended user:** Musicians and producers who want a local-first,
  cross-platform, open-source production environment that is approachable for a
  beginner without removing the routing, editing, and plug-in depth an
  experienced user needs.
- **Problem:** A music project has to survive recording or import, arrangement,
  editing, mixing, repeated saves, and export without forcing the user through a
  collection of disconnected tools or an online service.
- **Core promise:** A user can take audio and MIDI from an empty project to a
  saved, reopenable session and an exported mix using Dish Soap's bundled tools
  and supported third-party plug-ins.
- **Primary journey:** Create or open a project; record or import audio and MIDI;
  arrange and edit it; mix it through instruments and effects; save and reopen
  it without losing work; then export a mix or stems.
- **Alpha success signal:** People on Linux, macOS and Windows can download a
  build, start making music with it, and report what goes wrong.
- **First-beta success signal:** An outside tester can install an official
  package on a declared supported Linux, macOS or Windows system and complete
  that journey without developer tools, data loss, a serious audio failure, or
  an undocumented release-blocking limitation.
- **Constraints:** The local-first, format, content-licensing, and real-time
  boundaries below apply to every milestone. Important projects must remain
  recoverable, and release claims must not exceed the platforms and workflows
  actually tested. A download for a system is not a claim that it has been
  tested there; the README says what has.
- **Non-goals for the alpha and first beta:** Claiming stable or professional
  certification, VST2 support, analytics, or cloud-dependent project storage.
- **First-beta definition of finished:** The exact frozen candidate completes
  the primary journey on each supported system, every public-beta blocker below
  has evidence, material data-integrity, security, crash, and audio-output risks are
  addressed, and packages, corresponding source, known limitations, backup
  advice, and support routes are ready for the selected beta audience.

## Status labels

- **Now** — the public alpha: what is being released and fixed at the moment.
- **Next** — what it takes to call a release a beta, and the improvements that
  reports from the alpha point to.
- **Later** — worthwhile work without a scheduled release.
- **Exploring** — ideas that need design, evidence, or a maintainer decision.

Items can move as testing and user feedback change priorities. A roadmap entry is
complete only when the implementation, relevant tests, and user-facing
documentation are complete.

## Now — public alpha on Linux, macOS and Windows

The goal is to get Dish Soap into people's hands early, on all three systems,
and to fix what they run into. Alpha releases are marked as pre-releases.

- **User-visible result:** Anyone can download a build for their system, with
  both apps and every bundled plug-in, and report bugs and ideas on GitHub.
- **What has been tested so far:** Dish Soap has been used on Linux and macOS.
  It has not been used on Windows, or with real MIDI hardware or audio input
  devices on any system.
- **Major risks:** Project or media loss, unsafe audio output, plug-in failures,
  incorrect package or source contents, claims about systems that have not been
  tested, and privacy or redistribution mistakes.

### To release the first alpha

- Get the first complete macOS and Windows builds, including every bundled
  plug-in, from the release workflow, and fix what stops them from building,
  passing their tests or starting.
- Open the downloaded macOS and Windows packages on ordinary computers: follow
  the first-launch steps in the release notes, check that the bundled plug-ins
  are found, and play sound. Correct the steps where they are wrong.
- Turn on GitHub Discussions and private security reports, and check the
  bug-report, feature-request, Discussions and security links.
- Publish every download with its checksum, the complete matching source code,
  install steps, known limits and backup advice.

### While the alpha is out

- Fix data loss, crashes, dangerous or broken audio and security problems first.
- Find out from reports how Dish Soap behaves on Windows, with MIDI hardware and
  when recording from audio inputs, and keep the README's status up to date.
- Release fixes as new versions. Never replace the files of a version that is
  already out.

## Next — public beta

The beta comes when the alpha's serious problems are fixed and the checks below
are done on each system it supports. Reliability comes before new features.

- **User-visible result:** A tester can download a package for a declared
  supported system, make and preserve a small audio-and-MIDI project, play
  bundled or supported third-party plug-ins continuously without audio cutouts,
  and export the result.
- **Exit criteria:** The first-beta success signal and definition of finished in
  the product contract are met, with results recorded against the exact release
  candidate.
- **Dependencies and decisions:** Which versions of Linux, macOS and Windows and
  which audio systems are supported, the Ubuntu 22.04 build baseline for the
  Linux packages, whether to sign the macOS and Windows downloads, and
  representative hardware, plug-ins and testers for each system.

### Interface settled before the beta

The shell was rebuilt before the first public release so that testers do not
have to relearn it afterwards, and so that a later tablet version can be the
same layout at a larger scale rather than a second design.

- Done: one layout with a left rail, a single top bar, a timeline toolbar, a
  bar of actions for the selection, and a foldable dock. Every control is at
  least 36 px at 100% scale, and every action that needed a right-click,
  double-click or modifier key has a visible route. Automated press-target
  tests guard the sizes. The bundled plug-ins' editors have full-size controls,
  plain names, and displays that show what each plug-in is doing.
- Still to do before the beta: repeat the screen-reader passes against the new
  shell, announce status toasts to assistive technology, and try the layout on
  a real touch screen.
- Not included: tablet builds, and long-press and pinch gestures.

### Release validation

- Freeze a release candidate and make the app, plug-in metadata, packages, source
  tag, and release notes agree on the version.
- Pass the complete automated suite and package checks on Linux, macOS and
  Windows from the exact candidate commit.
- Test every download, including both Linux ones, on clean user profiles without
  developer dependencies; declare support only for systems actually tested.
- Exercise real audio interfaces and MIDI devices across representative sample
  rates, buffer sizes, device changes, recording, monitoring, and long sessions.
- Complete a focused project-preservation pass: Save, Save As, reopen, autosave,
  recovery, missing media, Unicode paths, timeline and Dumpster clips, linked
  MIDI sources, undo/redo, and export.
- Re-test bundled and representative third-party plug-ins for scan, load, state
  recall, automation, bypass, latency, sidechain routing, offline export, and
  failure isolation. Test bundled VST3 products in another host as well as Dish
  Soap.
- Confirm that the fix for the reported Linux playback cutouts holds up in real
  sessions, and check for cutouts on macOS and Windows. Verify sustained playback
  with bundled and third-party instruments/effects at representative sample
  rates and buffer sizes; record the audio backend, interface, CPU load, and
  dropout/xrun behavior, including with editors open.
- Validate keyboard navigation, screen scaling, small-window layouts, focus,
  visible labels, and screen-reader basics on each supported platform.

### Distribution and trust

- Finish the dependency, font, artwork, preset, sample, and notice inventory;
  include every required license and attribution in each shipped package.
- Verify the About panel and README accurately describe the license, warranty,
  source location, privacy boundaries, and official support routes.
- Audit runtime network behavior and confirm that the official build contains no
  usage analytics, advertising identifiers, behavioral profiling, or automatic
  project/audio/crash uploads. Describe optional networking accurately.
- Document how to check a download. Decide whether to sign and notarize the
  macOS download and sign the Windows one, so that neither system warns about it.
- Publish checksums, supported system/architecture details, known limitations,
  backup advice, and an exact source tag with every release.
- Clear every public-beta blocker before publishing the beta. Advisory,
  post-beta, and optional work does not keep it open.

### Beta support

- Use GitHub Issues for reproducible bugs and concrete feature requests, and
  Discussions for questions and early ideas.
- Resolve data-loss, serious audio, crash, and security problems before calling
  a release stable.
- Use GitHub Releases as the authoritative download and update history.

### Improvements guided by feedback

What comes first is chosen from real reports rather than feature count.

- Improve MIDI editing precision and discoverability, especially grid behavior,
  multi-selection, linked content, Dumpster workflows, and controller editing.
- Strengthen project and media portability, missing-media recovery, crash
  recovery, and compatibility with older project versions.
- Refine plug-in discovery, device-chain routing, external sidechains, latency
  compensation, automation, and problem-plug-in diagnostics.
- Profile realistic multitrack sessions and improve CPU, memory, disk streaming,
  startup, and scan performance without weakening real-time safety.
- Act on accessibility testing across keyboard, screen readers, contrast,
  scaling, and reduced-motion needs.
- Improve documentation and first-run guidance based on where testers get stuck.

## Later

- Broaden interchange testing for MusicXML, MIDI, stems, and project media.
- Expand CLAP compatibility as host and plug-in ecosystems mature.
- Add a deliberate, privacy-respecting manual update check if it proves useful.
  GitHub Releases remains the source of truth.
- Revisit additional packaging formats, including Flatpak, after the existing
  packages are supportable.
- Continue focused instrument and effect refinement when listening tests or user
  reports identify a concrete gap.
- Reconsider video-track playback and synchronization after the music-production
  workflow is stable.

## Exploring

- Whether the vocal pitch editor is ready to expose broadly after real-vocal
  listening, accuracy, workflow, and performance validation.
- Better session exchange with other audio applications without pretending that
  a proprietary project format can be reproduced exactly.
- Optional workflows that need substantial external models or services, such as
  stem separation, only if licensing, privacy, package size, and offline use can
  be handled responsibly.

## Product boundaries

- Dish Soap remains a local-first music application. Analytics and automatic
  uploads are not roadmap goals.
- VST2 support is out of scope. The project focuses on VST3, CLAP, and Audio
  Units on macOS.
- Generated or licensed content must be redistributable and documented. Private
  recordings and credentials do not belong in the repository or test artifacts.
- New audio-thread work must remain bounded, allocation-free, lock-free, and
  free of file/network I/O.
- Large features should not enter a release candidate without a clear user need,
  project-format implications, regression coverage, and a practical test plan.

## Keeping this roadmap useful

When proposing roadmap work:

1. Open a GitHub issue describing the user problem, scope, compatibility risks,
   and acceptance checks.
2. Put detailed designs and investigation notes in that issue or pull request,
   not in a second roadmap.
3. Update this file when an outcome changes priority or status, in the same
   change that causes it.
4. Add user-visible completed work to [CHANGELOG.md](CHANGELOG.md), also in the
   same change.
5. Update architecture or practical guides only when their durable guidance has
   changed.

For every release, read the whole roadmap: take out or update what the release
finishes, move what has changed priority, and then change the **Last reviewed
for** line to the new version. The release workflow will not make a release
until that line matches.

The roadmap should stay short enough to review in one sitting. Historical test
counts, local build logs, dated audits, and completed implementation diaries are
intentionally not maintained here.
