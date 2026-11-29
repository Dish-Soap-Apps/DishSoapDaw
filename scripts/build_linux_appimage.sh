#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 3 || $# -gt 4 ]]; then
    echo "usage: $0 <build-dir> <linuxdeploy> <type2-runtime> [output.AppImage]" >&2
    exit 2
fi
if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]]; then
    echo "AppImage production currently requires Linux x86_64" >&2
    exit 2
fi

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_root=$(cd -- "$script_dir/.." && pwd)
build_dir=$(cd -- "$1" && pwd)
linuxdeploy=$(cd -- "$(dirname -- "$2")" && pwd)/$(basename -- "$2")
runtime=$(cd -- "$(dirname -- "$3")" && pwd)/$(basename -- "$3")

if [[ ! -x "$linuxdeploy" ]]; then
    echo "linuxdeploy is not executable: $linuxdeploy" >&2
    exit 2
fi
if [[ ! -x "$runtime" ]]; then
    echo "AppImage type-2 runtime is not executable: $runtime" >&2
    exit 2
fi

version=$(sed -n 's/^set(CPACK_PACKAGE_VERSION "\([^"]*\)")$/\1/p' "$build_dir/CPackConfig.cmake")
if [[ -z "$version" ]]; then
    echo "Could not read CPACK_PACKAGE_VERSION from $build_dir/CPackConfig.cmake" >&2
    exit 1
fi

output=${4:-"$build_dir/DishSoap-${version}-Linux-x86_64.AppImage"}
appdir="$build_dir/DishSoap.AppDir"
rm -rf "$appdir"
mkdir -p "$appdir/usr/bin"

cmake --install "$build_dir" --config Release --component dishsoap --prefix "$appdir/usr/bin"
install -Dm644 "$repo_root/packaging/licenses/APPIMAGE-TYPE2-RUNTIME-LICENSE.txt" \
    "$appdir/usr/bin/licenses/APPIMAGE-TYPE2-RUNTIME-LICENSE.txt"
cmake -DROOT="$appdir/usr/bin" \
    -P "$repo_root/cmake/VerifyInstalledHelpers.cmake"

ln -s "Dish Soap" "$appdir/usr/bin/dish-soap"
install -Dm644 "$repo_root/packaging/linux/org.dishsoap.daw.appdata.xml" \
    "$appdir/usr/share/metainfo/org.dishsoap.daw.appdata.xml"

# linuxdeploy resolves the desktop Icon key by basename. Stage the canonical
# brand mark in a square SVG canvas, embedding the original PNG unchanged.
appimage_icon="$build_dir/dish-soap.svg"
python3 "$repo_root/scripts/prepare_appimage_icon.py" \
    "$repo_root/design/brand/DishSoapMark.png" "$appimage_icon"

deploy_args=(
    --appdir "$appdir"
    --executable "$appdir/usr/bin/Dish Soap"
    --executable "$appdir/usr/bin/Dish Soap Audio"
    --executable "$appdir/usr/bin/Dish Soap Plugin Scanner"
    --executable "$appdir/usr/bin/Dish Soap Plugin Worker"
    --executable "$appdir/usr/bin/dishsoap-mcp"
    --desktop-file "$repo_root/packaging/linux/org.dishsoap.daw.desktop"
    --icon-file "$appimage_icon"
    --custom-apprun "$repo_root/packaging/linux/AppRun"
)

# The plug-in modules stay in their VST3 bundles, where the host loads them;
# linuxdeploy only bundles the libraries they need and points their search
# path at them. (--library copied every module into usr/lib as well: an unused
# second copy of the whole suite, nearly half the AppImage.)
while IFS= read -r -d '' module; do
    deploy_args+=(--deploy-deps-only "$module")
done < <(find "$appdir/usr/bin/VST3" -type f -name '*.so' -print0)

APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1 \
    LINUXDEPLOY_OUTPUT_VERSION="$version" LDAI_OUTPUT="$output" \
    LDAI_RUNTIME_FILE="$runtime" \
    "$linuxdeploy" "${deploy_args[@]}" --output appimage

"$repo_root/scripts/audit_linux_bundle.sh" "$appdir"
if [[ ! -x "$output" ]]; then
    echo "linuxdeploy did not create $output" >&2
    exit 1
fi

echo "Created $output"
