#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: $0 <AppDir>" >&2
    exit 2
fi

appdir=$1
if [[ ! -d "$appdir" ]]; then
    echo "AppDir does not exist: $appdir" >&2
    exit 2
fi

for forbidden in 'libc.so*' 'libpthread.so*' 'libdl.so*' 'librt.so*' 'ld-linux*.so*'; do
    if find "$appdir" -type f -name "$forbidden" -print -quit | grep -q .; then
        echo "AppDir incorrectly bundles a host ABI library matching $forbidden" >&2
        exit 1
    fi
done

elf_count=0
while IFS= read -r -d '' candidate; do
    if ! readelf -h "$candidate" >/dev/null 2>&1; then
        continue
    fi
    elf_count=$((elf_count + 1))
    dependencies=$(ldd "$candidate" 2>&1 || true)
    if grep -Fq 'not found' <<<"$dependencies"; then
        echo "Unresolved dependency in $candidate:" >&2
        echo "$dependencies" >&2
        exit 1
    fi
done < <(find "$appdir" -type f -print0)

if (( elf_count == 0 )); then
    echo "AppDir contains no ELF binaries" >&2
    exit 1
fi

echo "Audited $elf_count ELF binaries; no unresolved or bundled host-ABI libraries"
