#!/usr/bin/env bash
# Build DishSoap-<version>-source.tar.gz: the complete corresponding source for
# the binaries built in <build-dir>, as AGPLv3 section 6 (and the GPL/LGPL terms
# of Ableton Link and the AppImage runtime's libfuse) require next to every
# binary download.
#
# GitHub's automatic tag archive holds only this repository. The binaries also
# contain the dependency sources configure fetched into <build-dir>/_deps, so
# this archive holds:
#   - the committed tree (git archive HEAD);
#   - deps/: JUCE (with Dish Soap's configure-time patches applied), CLAP,
#     Ableton Link with standalone Asio, Signalsmith Stretch and Linear, and
#     Catch2 for the tests, each without its .git folder, plus VERSIONS.txt;
#   - deps/offline.cmake, which builds from those copies with no network;
#   - deps/appimage-type2-runtime/ when RUNTIME_SOURCE_DIR names a checkout of
#     the AppImage runtime source at the pinned commit (the release job does).
#
# usage: scripts/make_source_archive.sh <build-dir> [output.tar.gz]
# The working tree must be clean (the archive is HEAD, and must match what was
# built); DISHSOAP_ALLOW_DIRTY_SOURCE=1 overrides that for local trials.
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "usage: $0 <build-dir> [output.tar.gz]" >&2
    exit 2
fi

repo_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=$(cd -- "$1" && pwd)
deps_dir="$build_dir/_deps"

if [[ "${DISHSOAP_ALLOW_DIRTY_SOURCE:-0}" != 1 ]] \
   && ! { git -C "$repo_root" diff --quiet HEAD -- && git -C "$repo_root" diff --cached --quiet; }; then
    echo "The working tree has uncommitted changes; the source archive is HEAD and must" >&2
    echo "match the built binaries. Commit or stash first (or set DISHSOAP_ALLOW_DIRTY_SOURCE=1)." >&2
    exit 1
fi

version=$(sed -n 's/^set(CPACK_PACKAGE_VERSION "\([^"]*\)")$/\1/p' "$build_dir/CPackConfig.cmake")
if [[ -z "$version" ]]; then
    echo "Could not read CPACK_PACKAGE_VERSION from $build_dir/CPackConfig.cmake" >&2
    exit 1
fi

name="DishSoap-${version}-source"
output=${2:-"$build_dir/$name.tar.gz"}
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
staging="$build_dir/source-archive"
root="$staging/$name"
rm -rf "$staging"
mkdir -p "$root/deps"
trap 'rm -rf "$staging"' EXIT

git -C "$repo_root" archive --format=tar HEAD | tar -x -C "$root"
commit=$(git -C "$repo_root" rev-parse HEAD)
commit_time=$(git -C "$repo_root" log -1 --format=%ct HEAD)

# FetchContent name : folder under _deps : folder under deps/
dependencies=(
    "JUCE:juce-src:juce"
    "clap:clap-src:clap"
    "ableton_link:ableton_link-src:ableton_link"
    "signalsmith-stretch:signalsmith-stretch-src:signalsmith-stretch"
    "signalsmith-linear:signalsmith-linear-src:signalsmith-linear"
    "Catch2:catch2-src:catch2"
)

{
    echo "Dish Soap $version source archive"
    echo "Dish Soap commit: $commit"
    echo
    echo "Dependency sources (as fetched and, for JUCE, patched by configure):"
} > "$root/deps/VERSIONS.txt"

{
    echo "# Builds Dish Soap from the dependency sources in this folder, with no"
    echo "# network access:"
    echo "#   cmake -C deps/offline.cmake -S . -B build -DCMAKE_BUILD_TYPE=Release"
    echo "set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL \"Build from deps/ only\")"
} > "$root/deps/offline.cmake"

for entry in "${dependencies[@]}"; do
    IFS=: read -r fetch_name source_folder target_folder <<< "$entry"
    source="$deps_dir/$source_folder"
    if [[ ! -d "$source" ]]; then
        echo "Missing dependency source $source; configure the build first." >&2
        exit 1
    fi
    mkdir -p "$root/deps/$target_folder"
    tar -C "$source" --exclude=.git --exclude=.github -cf - . | tar -x -C "$root/deps/$target_folder"
    revision=$(git -C "$source" rev-parse HEAD 2>/dev/null || echo "unknown")
    printf '  %-20s %s\n' "$target_folder" "$revision" >> "$root/deps/VERSIONS.txt"
    upper=$(printf '%s' "$fetch_name" | tr '[:lower:]' '[:upper:]')
    echo "set(FETCHCONTENT_SOURCE_DIR_${upper} \"\${CMAKE_CURRENT_LIST_DIR}/${target_folder}\" CACHE PATH \"\")" \
        >> "$root/deps/offline.cmake"
done

asio="$deps_dir/ableton_link-src/modules/asio-standalone"
if [[ ! -f "$root/deps/ableton_link/modules/asio-standalone/asio/LICENSE_1_0.txt" ]]; then
    echo "Ableton Link's standalone Asio submodule is missing from $asio" >&2
    exit 1
fi
printf '  %-20s %s\n' "asio-standalone" "$(git -C "$asio" rev-parse HEAD 2>/dev/null || echo unknown)" \
    >> "$root/deps/VERSIONS.txt"

if [[ -n "${RUNTIME_SOURCE_DIR:-}" ]]; then
    if [[ ! -d "$RUNTIME_SOURCE_DIR" ]]; then
        echo "RUNTIME_SOURCE_DIR is not a folder: $RUNTIME_SOURCE_DIR" >&2
        exit 1
    fi
    mkdir -p "$root/deps/appimage-type2-runtime"
    tar -C "$RUNTIME_SOURCE_DIR" --exclude=.git -cf - . | tar -x -C "$root/deps/appimage-type2-runtime"
    printf '  %-20s %s\n' "appimage-type2-runtime" \
        "$(git -C "$RUNTIME_SOURCE_DIR" rev-parse HEAD 2>/dev/null || echo unknown)" >> "$root/deps/VERSIONS.txt"
fi

cat > "$root/deps/README.md" <<EOF
# Corresponding source for Dish Soap $version

This archive is the complete source for the Dish Soap $version release binaries:
the Dish Soap repository at commit \`$commit\`, and in this folder the
non-system dependency sources compiled into them. Each dependency keeps its own
licence files; THIRD_PARTY_NOTICES.md lists what ships and under which terms.
VERSIONS.txt gives the exact upstream revision of each folder. JUCE is the
pinned upstream release with Dish Soap's small configure-time patches already
applied (the patch code is in \`cmake/\`; it skips patches already present).

## Build without network access

    cmake -C deps/offline.cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --target DishSoapDistribution --parallel

The release procedure itself is in RELEASE.md.

## The AppImage runtime

The AppImage's executable header is the AppImage type2 runtime, release
20251108, commit \`dd6cebedcbddde9c82f89b011e8e1d40b6e43868\`
(https://github.com/AppImage/type2-runtime). It statically links musl libc,
libfuse (LGPL 2.1), squashfuse 0.5.2, libzstd and zlib; its notice is in
\`packaging/licenses/APPIMAGE-TYPE2-RUNTIME-LICENSE.txt\`. When
\`appimage-type2-runtime/\` is present, it is that runtime's source at the pinned
commit, including the build scripts that fix the versions of the libraries it
links.
EOF

mkdir -p "$(dirname -- "$output")"
tar -C "$staging" --sort=name --owner=0 --group=0 --numeric-owner \
    --mtime="@$commit_time" -czf "$output" "$name"
(cd "$(dirname -- "$output")" && sha256sum "$(basename -- "$output")" > "$(basename -- "$output").sha256")
echo "Created $output"
