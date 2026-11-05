#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: tools/build-appimage.sh [--prepare-only]

Builds MDGUI with one job, stages a separate AppDir, and creates an AppImage.
--prepare-only stages the AppDir without requiring linuxdeploy.

Optional environment variables:
  MDGUI_APPIMAGE_TOOLS_DIR  directory with linuxdeploy-x86_64.AppImage,
                            linuxdeploy-plugin-qt-x86_64.AppImage,
                            appimagetool-x86_64.AppImage and runtime-x86_64
  MDGUI_APPIMAGE_OUTPUT_DIR new directory for AppDir and the AppImage
  MDGUI_BUILD_DIR           existing CMake build directory
EOF
}

if [[ ${1:-} == --help ]]; then
    usage
    exit 0
fi
if [[ $# -gt 1 || ( $# -eq 1 && $1 != --prepare-only ) ]]; then
    usage >&2
    exit 2
fi

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
workspace_dir=$(dirname -- "$source_dir")
build_dir=$(realpath -m -- "${MDGUI_BUILD_DIR:-$workspace_dir/mdgui-build}")
output_dir=$(realpath -m -- "${MDGUI_APPIMAGE_OUTPUT_DIR:-$workspace_dir/mdgui-appimage}")
tools_dir=$(realpath -m -- "${MDGUI_APPIMAGE_TOOLS_DIR:-$workspace_dir/mdgui-appimage-tools}")
appdir="$output_dir/AppDir"
linuxdeploy="$tools_dir/linuxdeploy-x86_64.AppImage"
qt_plugin="$tools_dir/linuxdeploy-plugin-qt-x86_64.AppImage"
appimagetool="$tools_dir/appimagetool-x86_64.AppImage"
runtime="$tools_dir/runtime-x86_64"

if [[ ! -f "$build_dir/CMakeCache.txt" ]]; then
    printf 'Configure the project first: cmake -S mdgui -B mdgui-build -DCMAKE_BUILD_TYPE=Release\n' >&2
    exit 1
fi
if [[ -e "$output_dir" ]]; then
    printf 'Output directory already exists: %s\nChoose a new MDGUI_APPIMAGE_OUTPUT_DIR.\n' "$output_dir" >&2
    exit 1
fi
if [[ ${1:-} != --prepare-only ]]; then
    for tool in "$linuxdeploy" "$qt_plugin" "$appimagetool"; do
        if [[ ! -x "$tool" ]]; then
            printf 'Missing executable: %s\nSee docs/APPIMAGE_BUILD.md.\n' "$tool" >&2
            exit 1
        fi
    done
    if [[ ! -f "$runtime" ]]; then
        printf 'Missing AppImage runtime: %s\nSee docs/APPIMAGE_BUILD.md.\n' "$runtime" >&2
        exit 1
    fi
    if [[ ! -x /usr/bin/qmake6 ]]; then
        printf 'Qt 6 qmake is required: /usr/bin/qmake6\n' >&2
        exit 1
    fi
fi

cmake --build "$build_dir" --target mdgui --parallel 1
mkdir -p -- "$appdir"
DESTDIR="$appdir" cmake --install "$build_dir" --prefix /usr

test -x "$appdir/usr/bin/mdgui"
test -f "$appdir/usr/share/applications/mdgui.desktop"
test -f "$appdir/usr/share/icons/hicolor/scalable/apps/mdgui.svg"
test -f "$appdir/usr/share/icons/hicolor/256x256/apps/mdgui.png"
ln -s -- usr/share/applications/mdgui.desktop "$appdir/mdgui.desktop"
ln -s -- usr/share/icons/hicolor/scalable/apps/mdgui.svg "$appdir/mdgui.svg"
ln -s -- usr/share/icons/hicolor/256x256/apps/mdgui.png "$appdir/mdgui.png"

if [[ ${1:-} == --prepare-only ]]; then
    ln -s -- usr/bin/mdgui "$appdir/AppRun"
    printf 'Staged AppDir: %s\n' "$appdir"
    exit 0
fi

# linuxdeploy creates AppRun and bundles the Qt libraries, plugins and hooks.
# appimagetool packs SquashFS with one processor for this Atom host.
cd -- "$output_dir"
export APPIMAGE_EXTRACT_AND_RUN=1
export QMAKE=/usr/bin/qmake6
export EXTRA_PLATFORM_PLUGINS='libqoffscreen.so;libqwayland.so'
"$linuxdeploy" --appdir "$appdir" \
    --executable "$appdir/usr/bin/mdgui" \
    --desktop-file "$appdir/usr/share/applications/mdgui.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/scalable/apps/mdgui.svg" \
    --plugin qt
"$appimagetool" --runtime-file "$runtime" \
    --mksquashfs-opt=-processors --mksquashfs-opt=1 \
    "$appdir" "$output_dir/MDGUI-x86_64.AppImage"

shopt -s nullglob
images=("$output_dir"/*.AppImage)
if [[ ${#images[@]} -ne 1 ]]; then
    printf 'Expected one AppImage in %s, found %s\n' "$output_dir" "${#images[@]}" >&2
    exit 1
fi
printf 'AppImage: %s\n' "${images[0]}"
