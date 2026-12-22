# Releasing Dish Soap

Every release has downloads for **Linux**, **macOS** and **Windows**, built on
GitHub from the same commit of one CMake tree; packaging is driven by CPack.
Having a download for a system does not mean it has been tested there. The
README says what has been.

## Every release: the changelog and the roadmap

Both are part of the release, not an afterthought:

- **[CHANGELOG.md](CHANGELOG.md)** has a section for every version. Add an entry
  in the same change as the work it describes: to the section marked
  *forthcoming* while there is one, otherwise under *Unreleased*. That section
  becomes the GitHub release notes, after the install steps in
  `packaging/release-notes-intro.md`. If it is longer than 20,000 characters,
  the notes use the summary above its first `###` heading and link to the rest.
- **[ROADMAP.md](ROADMAP.md)** changes whenever priorities or status do, and is
  read through for every release. Its **Last reviewed for** line records that.

`scripts/release_notes.py` holds every release to this. The test suite checks
that the current version has a changelog section. The release workflow refuses
to make a draft release unless that section has a date, nothing is left under
*Unreleased*, and the roadmap was reviewed for that version. It cannot judge the
writing, so read both. To run the same check yourself:

```bash
python3 scripts/release_notes.py --check --final
```

## What ships

| System | Download |
|---|---|
| Linux x86_64 | `DishSoap-<ver>-Linux-x86_64.AppImage`, and `DishSoap-<ver>-Linux.tar.gz` for computers without FUSE |
| macOS 11 or newer, Apple silicon and Intel in one | `DishSoap-<ver>-macOS.zip` |
| Windows 10 or 11, 64-bit | `DishSoap-<ver>-Windows.zip` |
| Source | `DishSoap-<ver>-source.tar.gz`, and `SHA256SUMS.txt` for every file |

Each archive contains the following (on macOS the helpers are inside
`Dish Soap.app`):

```
Dish Soap                  the DAW
Dish Soap Audio            the standalone audio editor
Dish Soap Plugin Scanner, Dish Soap Plugin Worker, dishsoap-mcp
                           helpers the DAW starts itself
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
The visual verifier checks the tracked baseline manifest, image hashes and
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
or regular-file substitutes for bundle directories. It also requires the license,
README, bug-report template, the third-party inventory, and the complete declared notice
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
that checksum separately from the ZIP or tarball. A local
package or passing startup smoke is not evidence of Gatekeeper acceptance,
hardware behavior, listening quality or support for another architecture/OS.

Release builds for x86_64 Linux also include an AppImage built on Ubuntu 22.04,
the project's oldest supported glibc baseline. The repository-owned builder
stages the same `dishsoap` install component, uses checksum-verified pinned
linuxdeploy tooling and a pinned type-2 runtime,
audits every staged ELF for unresolved dependencies and rejects bundled glibc
ABI libraries, and validates the desktop/AppStream metadata. CI launches both embedded applications through FUSE and again
from `--appimage-extract`; the `.tar.gz` remains the no-FUSE fallback.

`cpack` reads `CPACK_GENERATOR` from `cmake/Packaging.cmake`:

| OS      | Generators   | Output                         |
|---------|--------------|--------------------------------|
| macOS   | ZIP          | `DishSoap-<ver>-macOS.zip`     |
| Windows | ZIP          | `DishSoap-<ver>-Windows.zip`   |
| Linux   | TGZ          | `DishSoap-<ver>-Linux.tar.gz`  |

There is no macOS disk image on purpose: dragging only the app out of one would
leave its `VST3` folder behind. The Windows build includes Microsoft's C++
runtime, so nothing else has to be installed first.

Only the `dishsoap` CPack component is packaged, so the FetchContent
dependencies' own install rules (Signalsmith's `bin/ include/ lib/`) stay out
of the archive. Plugin auto-copy is off by default, so building or packaging
does not modify the current user's installed VST3 directory. At runtime the DAW
adds the package's sibling `VST3` directory to both first-run and manual scans,
alongside the user's configured and platform-standard locations.

To build a single generator: `cpack -G ZIP`.

## Automated builds

- **`ci.yml`** builds both apps and all offline tests on Linux for every pull
  request to `main`. Its **Run workflow** button also builds on Fedora and Arch,
  and on macOS and Windows when **Check macOS and Windows source portability**
  is ticked.
- **`release.yml`** makes the downloads. It only runs from its **Run workflow**
  button and has these jobs:
  1. *Changelog, roadmap and version*: the checks above, before anything is
     built.
  2. *Linux package and tests*: the apps, plug-ins and tests, the hosted
     plug-in and startup checks, the archive, the AppImage and the source
     archive.
  3. *macOS package* and *Windows package*: each package is unpacked again,
     checked for every plug-in, notice and helper, and both apps are started
     from it. The macOS programs must run on both kinds of Mac.
  4. *macOS tests* and *Windows tests*: the test suite on each.
  5. *Draft release*, only when asked for and only if all the others passed.

Without **draft release** ticked, it makes **test builds**: each finished
package is attached to the run, under *Artifacts*, even if another job fails.
You can also toggle Linux, macOS, and Windows individually for test builds
(draft releases require all three).
Compiling carries on past the first error, so one run shows as many problems as
it can. A full run takes hours. GitHub's standard machines are free for public
repositories; in a private one they use up the account's allowance, then cost
money, and macOS costs the most.

No builds run on ordinary pushes; only the privacy check does. A workflow being
set up is not evidence that a system has passed, so check the results of the
run itself.

## Making a release

1. **Try it first.** On GitHub, open **Actions > Release builds > Run
   workflow** on `main` with **draft release** left unticked. Fix what fails,
   download the packages, and try each one on a real computer.
2. **Set the version.** It is `project(DishSoap VERSION x.y.z ...)` in the
   top-level `CMakeLists.txt`, and names the packages too. Never reuse a version
   that has been published, not even to replace a broken download.
3. **Finish the changelog.** Give the version's heading its release date
   (`## x.y.z alpha — YYYY-MM-DD`, or without `alpha` or `beta` for a stable
   release), move anything under *Unreleased* into it, and start it with a short
   summary.
4. **Review the roadmap**, then change its **Last reviewed for** line.
5. **Check the install steps and limits** in `packaging/release-notes-intro.md`
   and the status in `README.md`. Claim only what has been tested.
6. **Publish the source** on `main`. Check the files and all of their history
   for private information first: deleting something in a new commit does not
   remove it from earlier ones.
7. **Make the draft.** Run **Release builds** again on `main`, this time with
   **draft release** ticked. If you run it again before publishing, it refreshes
   the same draft.
8. **Check the draft** on the **Releases** page. Nobody else can see it yet.
   Read the notes, try the downloads, check them against `SHA256SUMS.txt`, and
   do a full build from the source archive:
   `cmake -C deps/offline.cmake -S . -B build -DCMAKE_BUILD_TYPE=Release`, then
   build `DishSoapDistribution`.
9. **Publish it** with the button on the draft, keeping **Set as a pre-release**
   ticked for an alpha or beta. GitHub then creates the tag `vx.y.z` on the
   commit that was built. Do not push tags by hand: `git push --tags` also sends
   every other tag in the local repository, with its history.
10. **Start the next version.** Raise the version in `CMakeLists.txt`, and add
    its `forthcoming` section to the changelog with its first entry.

The source archive, made by `scripts/make_source_archive.sh`, holds the exact
tree that was built, the dependency sources that configuring fetched (JUCE with
its patches applied, CLAP, Ableton Link and standalone Asio, Signalsmith Stretch
and Linear, Catch2), the AppImage runtime's source at its pinned commit, and
`deps/offline.cmake` for a build with no network. The workflow checks that it
configures offline.

## Signing

The downloads are not signed, so macOS and Windows warn about them.
`packaging/release-notes-intro.md` tells people how to open them. Never ask
anyone to turn off a protection for their whole system, and never share signing
credentials.

- **macOS:** bundles only have an ad-hoc signature, which does not identify a
  publisher. Removing the warning takes an Apple Developer membership, a
  Developer ID signature on both apps and every plug-in, and notarization,
  checked on a clean Mac.
- **Windows:** removing the warning takes a code-signing certificate, with
  `signtool sign /fd sha256 /tr <timestamp>` on each `.exe` and `.vst3`. A new
  certificate can still cause a warning at first.
- **Linux:** there is nothing to sign. A detached signature of the checksums is
  optional.

## AGPLv3

Dish Soap is AGPLv3 (JUCE's open-source path). Release archives already include
`LICENSE`. Every binary download must have equivalent, no-charge access to the
complete corresponding source for that exact build. A moving development branch
is not the release source record, and the repository's automatic tag archive by
itself omits the non-system sources fetched during configuration. Publish and
retain the tested source asset alongside the binary release.
