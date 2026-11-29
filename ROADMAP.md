# Dish Soap DAW roadmap

Dish Soap is approaching its first public beta on Linux. This roadmap describes
intended outcomes, not a promise of dates or a complete implementation log. Shipped
changes belong in [CHANGELOG.md](CHANGELOG.md), durable technical decisions in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), and detailed work in GitHub issues.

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
- **First-beta success signal:** An outside tester can install an official
  Linux x86_64 package on a declared supported system and complete that journey
  without developer tools, data loss, a serious audio failure, or an undocumented
  release-blocking limitation.
- **Constraints:** The local-first, format, content-licensing, and real-time
  boundaries below apply to every milestone. Important projects must remain
  recoverable, and release claims must not exceed the platforms and workflows
  actually tested. The first public release targets Linux; the portable source
  remains, while macOS and Windows release work is deferred.
- **First-beta non-goals:** Adding new feature families, claiming stable or
  professional certification, VST2 support, analytics, or cloud-dependent
  project storage; publishing or certifying macOS and Windows packages.
- **First-beta definition of finished:** The exact frozen candidate completes
  the primary journey, every public-beta blocker in the release checklist has
  evidence, material data-integrity, security, crash, and audio-output risks are
  addressed, and packages, corresponding source, known limitations, backup
  advice, and support routes are ready for the selected beta audience.

## Status labels

- **Now** — release gates being worked on for the first public beta.
- **Next** — improvements to prioritize after the beta is usable by outside testers.
- **Later** — worthwhile work without a scheduled release.
- **Exploring** — ideas that need design, evidence, or a maintainer decision.

Items can move as testing and user feedback change priorities. A roadmap entry is
complete only when the implementation, relevant tests, and user-facing
documentation are complete.

## Now — first Linux public beta

The immediate goal is a trustworthy beta rather than more feature breadth.

- **User-visible result:** A tester can download the Linux x86_64 package for a
  declared supported system, make and preserve a small audio-and-MIDI project,
  play bundled or supported third-party plug-ins continuously without audio
  cutouts, and export the result.
- **Exit criteria:** The first-beta success signal and definition of finished in
  the product contract are met, with results recorded against the exact release
  candidate.
- **Dependencies and decisions:** Tested Linux distributions and audio backends,
  the Ubuntu 22.04 build baseline for x86_64 AppImage/archive packages, a working
  private security-reporting route, representative hardware and plug-ins, and a
  small outside-testing group.
- **Major risks:** Project or media loss, unsafe audio output, plug-in failures,
  incorrect package or source contents, unsupported platform claims, and privacy
  or redistribution mistakes.
- **Not included:** New feature families, speculative polish, and the stable
  release, plus macOS/Windows packaging, signing, and notarization. New work does
  not enter this milestone unless evidence shows that it blocks the primary
  journey or addresses a material safety or data risk.

### Interface settled before the beta

The shell was rebuilt before the first public release so that testers do not
have to relearn it afterwards, and so that a later tablet version can be the
same layout at a larger scale rather than a second design.

- Done: one layout with a left rail, a single top bar, a timeline toolbar, a
  bar of actions for the selection, and a foldable dock. Every control is at
  least 36 px at 100% scale, and every action that needed a right-click,
  double-click or modifier key has a visible route. Automated press-target
  tests guard the sizes.
- Still to do before the beta: repeat the screen-reader passes against the new
  shell, announce status toasts to assistive technology, and try the layout on
  a real touch screen.
- Not included: tablet builds, long-press and pinch gestures, and the bundled
  plug-ins' own editors, which keep their current look.

### Release validation

- Freeze a release candidate and make the app, plug-in metadata, packages, source
  tag, and release notes agree on the version.
- Pass the complete automated suite and Linux package verification from the
  exact candidate commit. macOS and Windows source checks are optional
  portability checks and do not gate the Linux beta.
- Test the Linux AppImage and archive fallback on clean user profiles without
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
- Resolve the reported Linux plug-in playback cutouts. Verify sustained playback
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
- Document Linux download verification and any optional release signature.
  macOS/Windows signing and notarization are deferred with their releases.
- Publish checksums, supported system/architecture details, known limitations,
  backup advice, and an exact source tag with every release.
- Clear every public-beta blocker before making the release public. Advisory,
  post-beta, and optional work does not keep the beta open.

### Beta support

- Use GitHub Issues for reproducible bugs and concrete feature requests; enable a
  private security-reporting route before launch.
- Start with a small outside-testing group and resolve data-loss, serious audio,
  crash, and security problems before calling the release stable.
- Use GitHub Releases as the authoritative download and update history. Do not
  silently replace binaries under the same version.

## Next — feedback-driven hardening

Priorities after the first beta will be selected from real reports rather than
feature count.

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
- Improve documentation and first-run guidance based on where beta testers get
  stuck.
- Revisit macOS and Windows releases once the Linux workflow is reliable and
  supportable. Keep source portability, then validate their packages, audio
  backends, clean-machine startup, and signing policy as separate milestones.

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
3. Update this file only when an outcome changes priority or status.
4. Add user-visible completed work to [CHANGELOG.md](CHANGELOG.md).
5. Update architecture or practical guides only when their durable guidance has
   changed.

The roadmap should stay short enough to review in one sitting. Historical test
counts, local build logs, dated audits, and completed implementation diaries are
intentionally not maintained here.
