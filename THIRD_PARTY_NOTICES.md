# Third-party components and shipped-content inventory

Dish Soap DAW is released under the GNU Affero General Public License version 3.
This document records the third-party code and content included in, or used to
produce, official release artifacts. Maintained license and notice texts are
installed in the `licenses/` folder beside packaged applications.

This inventory follows the release build declared by the repository. A final
release must still run package verification on the exact artifacts being
published; operating-system libraries selected for a Linux AppImage are also
recorded from that artifact.

## Shipped products

| Product | Third-party code/content compiled or embedded |
| --- | --- |
| Dish Soap DAW | JUCE and the applicable JUCE-bundled components below; CLAP; Ableton Link and standalone Asio; Signalsmith Stretch and Linear; Inter and Space Mono; Dish Soap mark and wordmark |
| Dish Soap Audio | JUCE and applicable bundled components; Signalsmith Stretch and Linear; Inter and Space Mono; Dish Soap mark and wordmark |
| Plugin Scanner and Plugin Worker | JUCE and applicable bundled components; CLAP |
| 59 bundled VST3 products | JUCE, its VST3 SDK copy, and applicable JUCE-bundled components; first-party processor code and factory programs |
| Linux AppImage | All of the above, the pinned AppImage type-2 runtime, and the shared libraries selected by linuxdeploy for that artifact |

The normal release package does not include the standalone wrappers generated
for plug-in development or any test executable.

## Direct production dependencies

| Component | Exact source revision | Copyright / license | Where used | Redistribution requirement |
| --- | --- | --- | --- | --- |
| JUCE | 8.0.13, commit `7c9d3783b127263d72bb65fe0a7e2dc8a02a7ac2` | Raw Material Software Limited; AGPLv3 or commercial | Both apps, helpers, and all VST3s | Dish Soap uses JUCE under AGPLv3. Preserve the JUCE notice, provide the corresponding Dish Soap source, and retain notices for the JUCE-bundled code listed below. Repository CMake applies small, reviewable JUCE patches at configure time; those patch files are part of the corresponding source. |
| CLAP headers | 1.2.10, commit `195b42a004144fab0b3cf95e9c067187d15365b7` | Copyright 2021 Alexandre Bique; MIT | DAW host, scanner, and worker | Retain the copyright and MIT permission notice. No CLAP plug-in binary is bundled. |
| Signalsmith Stretch | commit `57b93f4e9206a089a45387eaa39bdc9f310d3308` (`1.1.0-62-g57b93f4`) | Copyright 2022 Geraint Luff / Signalsmith Audio Ltd.; MIT | Both apps | Retain the copyright and MIT permission notice. Header-only code is compiled into the applications. |
| Signalsmith Linear | 0.3.1, commit `5668673560146a9cfe38c25315071e3fd68c8317` | Copyright 2025 Signalsmith Audio; MIT | Both apps through Signalsmith Stretch | Retain the copyright and MIT permission notice. Apple builds use the operating system Accelerate framework; other builds use the library's built-in implementation. |
| Ableton Link | Link 4.0, commit `e9a2e414d63f55f1aad158370b007a6fbdc1eeb9` | Copyright 2016 Ableton AG; GPL version 2 or later | Dish Soap DAW only | Preserve the Link license and make corresponding source available. Dish Soap's AGPLv3 distribution is compatible with Link's “GPLv2 or later” option. Link is optional local-network synchronization, not analytics. |
| standalone Asio | tag `asio-1-36-0`, commit `231cb29bab30f82712fcd54faaea42424cc6e710` | Copyright 2003–2025 Christopher M. Kohlhoff; Boost Software License 1.0 | Dish Soap DAW through Ableton Link | Retain the copyright notice and Boost license where required. This is the networking C++ library, not Steinberg's similarly named audio-driver SDK. |

FetchContent pins appear in `CMakeLists.txt`; Signalsmith Stretch's pinned
source declares Linear 0.3.1, and Ableton Link pins the standalone Asio
submodule. Catch2 is listed separately below because it is not linked into any
release product.

## Code bundled by JUCE

JUCE builds these components into the modules used by Dish Soap. They are not
separate dynamic libraries in the macOS or Windows archives.

| Component in JUCE 8.0.13 | Version | Copyright / license | Requirement |
| --- | --- | --- | --- |
| Steinberg VST3 SDK | 3.8.0 | Copyright 2025 Steinberg Media Technologies GmbH; MIT | Retain the copyright and MIT notice. Used by the host and every bundled VST3. |
| FLAC | 1.4.3 | Copyright 2000–2009 Josh Coalson and 2011–2023 Xiph.Org Foundation; BSD-style | Reproduce the copyright, conditions, and disclaimer with binary distributions. |
| Ogg/Vorbis | libvorbis 1.3.7 and JUCE's accompanying Ogg sources | Copyright 2002–2020 Xiph.org Foundation; BSD-style | Reproduce the copyright, conditions, and disclaimer with binary distributions. |
| Independent JPEG Group library | 9f | Copyright 1991–2024 Thomas G. Lane, Guido Vollbeding, and contributors; IJG license | Include the upstream README containing its copyright and no-warranty notice. |
| libpng | 1.6.37 | PNG Reference Library authors and contributors; libpng license | Preserve the complete notice and do not misrepresent origin. |
| zlib | 1.3.1 | Jean-loup Gailly and Mark Adler; zlib license | Preserve the notice, do not misrepresent origin, and mark altered source versions. |
| HarfBuzz | 10.1.0 | HarfBuzz copyright holders; Old MIT | Preserve the copyright and permission/disclaimer text. |
| SheenBidi | 2.9.0 | Tehreer/SheenBidi contributors; Apache License 2.0 | Include the Apache 2.0 license and preserve applicable notices. |

JUCE source also contains SDKs and libraries for configurations Dish Soap does
not build. AAX, ASIO audio-driver support, LV2 hosting, Oboe/Android, Box2D,
CHOC/QuickJS, and JUCE example assets are not part of the release binaries.
Audio Unit hosting on macOS uses JUCE's host adapter and Apple system frameworks;
Dish Soap does not distribute an Audio Unit plug-in or Apple's AudioUnit SDK.

## Fonts and artwork

| Content | Exact shipped files and identity | Copyright / license | Where used |
| --- | --- | --- | --- |
| Inter 4.1 | `InterRegular.ttf` (SHA-256 `40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82`) and `InterSemiBold.ttf` (SHA-256 `78a843fade9d4612a5567302fb595b56976eb5fcebf4fea5a5912d638bafcde3`), from the official release `Inter-4.1.zip` (`extras/ttf/`) | Copyright 2016 The Inter Project Authors; SIL Open Font License 1.1 | Embedded in both applications for interface text and headings |
| Space Mono 1.003 | `SpaceMonoRegular.ttf` (SHA-256 `95837e182baeeada83368f7748db28357f0a1b75c6b84ff7065b5edf933c8e18`) | Copyright 2016 The Space Mono Project Authors; SIL Open Font License 1.1 | Embedded in both applications for monospaced readouts |
| Dish Soap artwork | `DishSoapMark.png`, 1024x1024 (SHA-256 `29358b482108ccebaa7fbea1273115eea7349661c1e12661f0f1df978664d5de`), `DishSoapMarkSmall.svg` (SHA-256 `fa237162c5462055b03cdcc7353d51658ae71c62110d85ac0aa7ecc665f72a1b`), and `DishSoapWordmark.png`, 3000x1141 (SHA-256 `e8efcd4aabda5198a91d7108a5d116c20014d47b05606925d1400d9b64db2edd`) | Original project artwork; distributed as part of Dish Soap under the project license. The wordmark letters are outlines of Fredoka (Copyright 2016 The Fredoka Project Authors; SIL Open Font License 1.1); no font file is shipped | Application icons, interface branding, README, and Linux desktop metadata |

The font files are unmodified. Each release package includes the complete OFL
notice for each family. The three files above under `design/brand/` are the only artwork
embedded by CMake or staged by the Linux packaging script. Other design-source
files in the repository are not installed into release packages.

## Presets, samples, impulse responses, and test media

- Factory programs are first-party parameter tables compiled from the plug-in
  source. No third-party preset file is installed.
- Bundled synthesizers and drum instruments generate their factory sound in
  code. No sample library is embedded or installed.
- Sampler, DrumMachine, Beats, Particle Sampler, Amp, and Convolution can load
  user-selected audio or impulse responses. Release packages contain none of
  that user content and no third-party cabinet IR.
- Vocal-pitch recordings under `tests/fixtures/` are test-source material, not
  application resources and not package inputs. Their CC BY 4.0 attribution is
  retained in `tests/fixtures/vocal-pitch/ATTRIBUTION.md`.
- Visual-baseline PNGs under `tests/` are first-party regression artifacts and
  are not installed.

## Platform-provided and platform-packaged components

macOS artifacts dynamically use Apple frameworks and system libraries. A staged
macOS package audit found no non-system dynamic library in either app, either
helper, or any of the 59 VST3 binaries; their dynamic paths were all under
`/System/Library/Frameworks` or `/usr/lib`. Windows artifacts use Windows system
libraries. These are referenced from the operating system and are not copied
into the ZIP or DMG.

The normal Linux `.tar.gz` similarly relies on compatible system libraries. The
AppImage is different: linuxdeploy copies selected non-core shared libraries and
their distribution copyright files. The current staging audit found Brotli,
bzip2, and libpng shared libraries; the exact list can change with the frozen
Ubuntu build image. `scripts/audit_linux_bundle.sh` rejects bundled glibc/loader
ABI libraries and verifies that the final AppDir has no unresolved ELF
dependencies. The final artifact inventory must record every copied library and
the corresponding `usr/share/doc/*/copyright` file.

The AppImage executable header is pinned to type2-runtime release `20251108`,
commit `dd6cebedcbddde9c82f89b011e8e1d40b6e43868`, SHA-256
`2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d`.
Its upstream license is MIT and records statically linked musl libc, libfuse
(LGPL 2.1), squashfuse, libzstd, and zlib. Preserve that notice, the applicable
third-party terms/source obligations (especially libfuse's LGPL requirements),
and the exact runtime source reference with the AppImage. The release's
corresponding-source archive (`scripts/make_source_archive.sh`) includes that
runtime source at the pinned commit, with the build scripts that fix the
versions of the libraries it links, alongside every other dependency source.

## Build and test tools not shipped

| Component | Version | License | Purpose |
| --- | --- | --- | --- |
| Catch2 | 3.7.1, commit `fa43b77429ba76c462b1898d6cd2f2d7a9416b14` | Boost Software License 1.0 | Test executables only |
| CMake | 3.24 minimum | BSD 3-Clause | Configure/build/package tool |
| linuxdeploy | `1-alpha-20251107-1`, commit `cc7b864`; verified release SHA-256 `c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d` | MIT | Builds the AppDir; tool binary is not shipped |
| linuxdeploy AppImage plugin | `1-alpha-20250213-1`; verified asset SHA-256 `992d502a248e14ab185448ddf6f6e7d25558cb84d4623c354c3af350c25fccb3` | MIT | Converts the audited AppDir to an AppImage; tool binary is not shipped |

Compilers, linkers, Git, Python, CPack, platform SDKs, and CI runner utilities are
build tools, not files in the release payload. Their runtimes may create normal
platform dependencies described above.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH. Ableton and
Ableton Link are trademarks of Ableton AG. Audio Units and macOS are trademarks of
Apple Inc., registered in the U.S. and other countries. Linux is the registered
trademark of Linus Torvalds in the U.S. and other countries. Windows is a
trademark of the Microsoft group of companies. Other names may be trademarks of
their respective owners. Dish Soap is an independent project and is not
affiliated with or endorsed by these companies. Supporting a plug-in format or a
synchronization protocol in Dish Soap uses its name only to describe
compatibility.

## Updating this inventory

Any dependency, font, embedded resource, factory content, package rule, or Linux
runtime change must update this document in the same pull request. Before a
release:

1. compare FetchContent pins and submodule revisions with the table above;
2. inspect binary link dependencies on every platform;
3. verify all required files in `licenses/` after extracting the package;
4. inspect the final AppImage library and distribution-copyright inventory;
5. confirm no source-only test/design media entered the package; and
6. retain the exact source tag and build instructions for the published binary.

This inventory is a technical record, not legal advice. When a license's
requirements are uncertain, obtain qualified review before distribution.
