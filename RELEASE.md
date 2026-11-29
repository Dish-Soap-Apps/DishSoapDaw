# Releasing Dish Soap

The first public beta ships **Linux x86_64** packages. Dish Soap retains macOS,
Linux, and Windows source portability in one CMake tree; packaging is driven by
CPack. macOS and Windows package publication, platform certification, signing,
and notarization are deferred until the Linux release is reliable.

This page is the technical build and packaging procedure.

## What ships

The Linux release archive contains:

```
Dish Soap                  the DAW
Dish Soap Audio            the standalone audio editor
VST3/<Product>.vst3          every bundled instrument + effect
LICENSE, README.md
THIRD_PARTY_NOTICES.md          shipped dependency and content inventory
BUG_REPORT_TEMPLATE.md     reproducible, privacy-conscious issue report
licenses/                     complete notices for direct dependencies,
                              JUCE-bundled code, and embedded fonts
```

Builds have **no release identity signature**. macOS development artifacts
receive only a timestamp-free ad-hoc signature so their completed bundle
resources have a valid local seal. Developer ID signing and notarisation (macOS)
and Authenticode (Windows) are separate downstream steps — see *Signing*, below.

## Build + package locally

CMake 3.24 or newer is required by the pinned Signalsmith dependencies.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target DishSoapDistribution DishSoapTests --parallel
ctest --test-dir build --build-config Release --output-on-failure
cmake --build build --config Release --target DishSoapHostedSessionSmoke
cmake --build build --config Release --target DishSoapStartupSmoke
python3 scripts/verify_visual_baseline.py
cd build && cpack
cd ..
cmake -DBUILD_DIR=build -DSMOKE_STARTUP=ON -P cmake/VerifyPackagedArchive.cmake
```

`DishSoapStartupSmoke` launches both GUI applications with a private
`--startup-smoke` switch; each must finish constructing, enter the message loop
and service its self-exit timer. The smoke path deliberately skips external
audio-device daemons and first-run scans; dedicated engine/scanner tests cover
those behaviors without making package startup depend on hardware. Prefix that
target with `xvfb-run -a` on Linux.
`DishSoapHostedSessionSmoke` loads bundled VST3 products through the production
host and checks sustained instrument playback on Linux. Prefix it with
`xvfb-run -a` on a headless Linux system. It complements real-device listening
tests; it does not establish that a sound card or third-party plug-in is reliable.
The visual verifier checks the tracked macOS baseline manifest, image hashes and
window geometry without launching an application.
`VerifyPackagedArchive.cmake` selects the host's ZIP or tarball, extracts it into
an isolated, freshly named build-tree directory, reuses the strict installed-layout verifier,
and launches both packaged applications through the same self-exiting startup
path. Run that command under `xvfb-run -a` on Linux.
`DishSoapDistribution` builds both shipped apps, scanner/worker helpers and every
declared VST3. `DishSoapTests` builds the separate regression/listening tools;
run CTest as shown before handing off a release. The default all-target build is
still available when standalone plugin apps and other development tools are wanted.
Installation and CPack consume the existing build: their implicit all-target
dependency is disabled so preinstall cannot pull development-only targets back
into a distribution-only build. Always build `DishSoapDistribution` and run the
test gates first; invoking CPack alone is not a build or freshness check.
The default verifier checks the exact VST3 product names against the declarations
in `src/plugins/CMakeLists.txt`, not merely their count, and rejects symbolic-link
or regular-file substitutes for bundle directories. It also requires all three
tester documents, the third-party inventory, and the complete declared notice
set. A caller supplying `EXPECTED_VST3_COUNT` explicitly retains the
legacy count-only inventory check for a separately assembled subset.

Keep only one matching host archive in the selected `BUILD_DIR`; use `cpack -B`
with a new output folder for each tester build to preserve previous packages.
The verifier never removes a previous extraction: an explicit `EXTRACT_ROOT`
must be a nonexistent path, and omitting it chooses a fresh random leaf. Failed
extractions remain available for diagnosis. `PackageVerificationTests` covers
inventory errors and protection of existing extraction folders without launching
either application.

For tester handoffs, identify the exact archive, CPU architecture and whether the
source tree contains uncommitted changes; a Git commit alone does not identify a
dirty-tree build. CPack emits a `.sha256` file beside each archive; give testers
that checksum separately from the ZIP/DMG/tarball. A local
package or passing startup smoke is not evidence of Gatekeeper acceptance,
hardware behavior, listening quality or support for another architecture/OS.

Tagged x86_64 Linux releases additionally build an AppImage from Ubuntu 22.04,
the project's oldest supported glibc baseline. The repository-owned builder
stages the same `dishsoap` install component, uses checksum-verified pinned
linuxdeploy tooling and a pinned type-2 runtime,
audits every staged ELF for unresolved dependencies and rejects bundled glibc
ABI libraries, and validates the desktop/AppStream metadata. CI launches both embedded applications through FUSE and again
from `--appimage-extract`; the `.tar.gz` remains the no-FUSE fallback.

`cpack` reads `CPACK_GENERATOR` from `cmake/Packaging.cmake`:

| OS      | Generators   | Output                         |
|---------|--------------|--------------------------------|
| macOS   | ZIP, DragNDrop | `DishSoap-<ver>-Darwin.zip` + `.dmg` |
| Windows | ZIP          | `DishSoap-<ver>-Windows.zip`   |
| Linux   | TGZ          | `DishSoap-<ver>-Linux.tar.gz`  |

Only the `dishsoap` CPack component is packaged, so the FetchContent
dependencies' own install rules (Signalsmith's `bin/ include/ lib/`) stay out
of the archive. Plugin auto-copy is off by default, so building or packaging
does not modify the current user's installed VST3 directory. At runtime the DAW
adds the package's sibling `VST3` directory to both first-run and manual scans,
alongside the user's configured and platform-standard locations.

To build a single generator: `cpack -G ZIP`.

## Automated builds (CI)

`.github/workflows/ci.yml` separates Linux release checks from optional portability:

- pull requests targeting `main` build both apps plus all offline tests on
  Linux, which keeps contributor feedback fast;
- the manual **Run workflow** action runs Linux core and Linux distribution
  checks; enable **Check macOS and Windows source portability** when those
  additional core builds are useful;
- `v*` tags build the complete app/plugin suite on Linux, run the full tests,
  check hosted plug-in playback, verify the archive and AppImage, and upload
  `DishSoap-Linux-<tag>` artifacts.

macOS and Windows portability results do not block the Linux public beta. Their
packaging generators and build instructions remain available for development,
but they are not published or claimed as supported release downloads yet.

Fetched dependencies and compiler output are cached separately. Ordinary pushes
do not spend macOS/Windows minutes compiling every bundled plugin.

There is no scheduled nightly workflow or ordinary branch-push trigger. Check
the actual Actions results before cutting a release tag; a configured workflow
does not establish that a platform has passed. Repository visibility and billing
are maintainer decisions, separate from preparing or testing a release.

## Cutting a versioned release

Before the first public release, review the tracked tree **and Git history** for
private information and local development artifacts. Confirm the intended
changes are on the default branch, review open/closed issues and pull requests
and retained Actions artifacts, and verify the public contact is
[EpicureofCrayons](https://github.com/EpicureofCrayons). A deletion in a new commit
does not remove content from earlier commits or other branches. Any history
rewrite requires a separate backup and coordinated approval.

1. Bump `project(DishSoap VERSION x.y.z ...)` in the top-level `CMakeLists.txt`
   (this feeds both the app/plugin versions and the package file names).
2. Update any changelog / release notes.
3. Commit, then tag: `git tag vx.y.z && git push --tags`.
   The tag triggers the Linux packaging job; download its tested artifacts.
4. The release job also builds `DishSoap-x.y.z-source.tar.gz` with
   `scripts/make_source_archive.sh`: the exact tagged tree, the dependency
   sources configure fetched (JUCE with its patches applied, CLAP, Ableton Link
   and standalone Asio, Signalsmith Stretch and Linear, Catch2), the AppImage
   runtime's source at its pinned commit, and `deps/offline.cmake` for a build
   with no network. The job checks that it configures offline. Before
   publishing, test a full fresh build from the downloaded source asset:
   `cmake -C deps/offline.cmake -S . -B build -DCMAKE_BUILD_TYPE=Release`, then
   build `DishSoapDistribution`.
5. (Optional) Sign the binaries, then attach the binary archives, checksums, and
   corresponding-source archive to the same GitHub Release.

## Signing (Linux now; other platforms deferred)

Linux packages use checksums, with an optional detached release signature. The
macOS and Windows procedures below apply when those releases are selected; they
are not gates for the first Linux beta.

- **macOS** — the release owner supplies a Developer ID signing/notarization
  process and verifies the result on a clean Mac. Ad-hoc build signatures are
  not publisher identity signatures. Do not distribute signing credentials or
  ask testers to disable system-wide protections; record any launch warning.
- **Windows** — `signtool sign /fd sha256 /tr <timestamp>` each `.exe` / `.vst3`.
- **Linux** — no OS signing; distribute the tarball (optionally with a GPG
  signature / checksums).

## AGPLv3

Dish Soap is AGPLv3 (JUCE's open-source path). Release archives already include
`LICENSE`. Every binary download must have equivalent, no-charge access to the
complete corresponding source for that exact build. A moving development branch
is not the release source record, and the repository's automatic tag archive by
itself omits the non-system sources fetched during configuration. Publish and
retain the tested source asset alongside the binary release.
