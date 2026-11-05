#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: tools/build-appimage.sh [--prepare-only|--fetch-tools]

Builds MDGUI with one job, stages a separate AppDir, and creates an AppImage.
--prepare-only stages the AppDir without requiring linuxdeploy.
--fetch-tools downloads and verifies the AppImage tools and mmdr, then exits.
Missing tools and mmdr are fetched automatically for a full build.

Optional environment variables:
  MDGUI_APPIMAGE_TOOLS_DIR  directory with linuxdeploy-x86_64.AppImage,
                            linuxdeploy-plugin-qt-x86_64.AppImage,
                            appimagetool-x86_64.AppImage and runtime-x86_64
  MDGUI_APPIMAGE_OUTPUT_DIR new directory for AppDir and the AppImage
  MDGUI_BUILD_DIR           existing CMake build directory
  MDGUI_MERMAID_EXECUTABLE  optional local mmdr instead of the pinned release
  QMAKE                     Qt 6 qmake path (auto-detected if omitted)
EOF
}

case ${1:-} in
    --help) usage; exit 0 ;;
    --prepare-only|--fetch-tools|'') ;;
    *) usage >&2; exit 2 ;;
esac
if [[ $# -gt 1 ]]; then usage >&2; exit 2; fi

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
mmdr_archive="$tools_dir/mmdr-x86_64-unknown-linux-gnu.tar.gz"
mmdr_tool="$tools_dir/mmdr"
mmdr_archive_sha256=e1da47b758769bff21b82a480fad640a3b893a90fc0dc321551486f8b50c7200

if [[ $(uname -m) != x86_64 ]]; then
    printf 'This script currently supports Linux x86_64 only.\n' >&2
    exit 1
fi

downloaded=0
fetchAsset() {
    local repo=$1 name=$2 target="$tools_dir/$2" digest part
    if [[ -f "$target" ]]; then return; fi
    for program in curl python3 sha256sum; do
        if ! command -v "$program" >/dev/null 2>&1; then
            printf 'Required for downloading AppImage tools: %s\n' "$program" >&2
            exit 1
        fi
    done
    digest=$(curl -fLsS --retry 2 --max-time 30 \
        "https://api.github.com/repos/$repo/releases/tags/continuous" |
        python3 -c 'import json, sys
name = sys.argv[1]
assets = json.load(sys.stdin).get("assets", [])
matches = [asset for asset in assets if asset.get("name") == name]
if len(matches) != 1 or not str(matches[0].get("digest", "")).startswith("sha256:"):
    raise SystemExit("GitHub release has no SHA-256 digest for " + name)
print(matches[0]["digest"][7:])' "$name")
    if [[ ! $digest =~ ^[0-9a-f]{64}$ ]]; then
        printf 'Invalid SHA-256 digest for %s\n' "$name" >&2
        exit 1
    fi
    part="$target.part"
    printf 'Downloading %s from %s\n' "$name" "$repo"
    curl -fLsS --retry 2 --max-time 300 --output "$part" \
        "https://github.com/$repo/releases/download/continuous/$name"
    if ! printf '%s  %s\n' "$digest" "$part" | sha256sum -c -; then
        rm -f -- "$part"
        printf 'Checksum mismatch for %s; retry the build.\n' "$name" >&2
        exit 1
    fi
    mv -- "$part" "$target"
    downloaded=1
}

fetchMmdr() {
    if [[ ! -f "$mmdr_archive" ]]; then
        if ! command -v curl >/dev/null 2>&1; then
            printf 'curl is required to download mmdr.\n' >&2
            exit 1
        fi
        printf 'Downloading mmdr 0.3.1 for Linux x86_64\n'
        curl -fLsS --retry 2 --max-time 300 --output "$mmdr_archive.part" \
            'https://github.com/1jehuang/mermaid-rs-renderer/releases/download/v0.3.1/mmdr-x86_64-unknown-linux-gnu.tar.gz'
        mv -- "$mmdr_archive.part" "$mmdr_archive"
    fi
    printf '%s  %s\n' "$mmdr_archive_sha256" "$mmdr_archive" | sha256sum -c -
    tar -xOzf "$mmdr_archive" ./mmdr > "$mmdr_tool.part"
    chmod +x -- "$mmdr_tool.part"
    mv -- "$mmdr_tool.part" "$mmdr_tool"
    "$mmdr_tool" --help >/dev/null
}

writeToolChecksums() {
    local files=(linuxdeploy-x86_64.AppImage linuxdeploy-plugin-qt-x86_64.AppImage
        appimagetool-x86_64.AppImage runtime-x86_64)
    if [[ -f "$mmdr_archive" ]]; then files+=("${mmdr_archive##*/}"); fi
    if [[ -f "$mmdr_tool" ]]; then files+=(mmdr); fi
    (cd -- "$tools_dir" && sha256sum "${files[@]}" > SHA256SUMS)
}

if [[ ${1:-} != --prepare-only ]]; then
    mkdir -p -- "$tools_dir"
    fetchAsset linuxdeploy/linuxdeploy linuxdeploy-x86_64.AppImage
    fetchAsset linuxdeploy/linuxdeploy-plugin-qt linuxdeploy-plugin-qt-x86_64.AppImage
    fetchAsset AppImage/appimagetool appimagetool-x86_64.AppImage
    fetchAsset AppImage/type2-runtime runtime-x86_64
    if [[ $downloaded -eq 0 && -f "$tools_dir/SHA256SUMS" ]]; then
        (cd -- "$tools_dir" && sha256sum --ignore-missing -c SHA256SUMS)
    fi
    chmod +x -- "$linuxdeploy" "$qt_plugin" "$appimagetool"
    if [[ ${1:-} == --fetch-tools ]]; then
        fetchMmdr
        writeToolChecksums
        printf 'Tools ready: %s\n' "$tools_dir"
        exit 0
    fi
    writeToolChecksums
fi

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
    qmake_path=$(command -v "${QMAKE:-qmake6}" 2>/dev/null || true)
    if [[ -z "$qmake_path" && -z ${QMAKE:-} ]]; then
        qmake_path=$(command -v qmake 2>/dev/null || true)
    fi
    if [[ -z "$qmake_path" || ! -x "$qmake_path" || \
          $("$qmake_path" -query QT_VERSION 2>/dev/null) != 6.* ]]; then
        printf 'Qt 6 qmake is required; set QMAKE=/path/to/qmake6.\n' >&2
        exit 1
    fi
    qt_plugins_dir=$("$qmake_path" -query QT_INSTALL_PLUGINS)
    if [[ ! -d "$qt_plugins_dir/platforms" ]]; then
        printf 'Qt platform plugins not found under %s\n' "$qt_plugins_dir" >&2
        exit 1
    fi
    platform_plugins=()
    for plugin in libqoffscreen.so libqwayland.so libqwayland-egl.so libqwayland-generic.so; do
        if [[ -f "$qt_plugins_dir/platforms/$plugin" ]]; then
            platform_plugins+=("$plugin")
        fi
    done
fi

cmake --build "$build_dir" --target mdgui --parallel 1
release_version=$(tr -d '\r\n' < "$source_dir/VERSION")
built_version=$(tr -d '\r\n' < "$build_dir/release-version.txt")
if [[ "$built_version" != "$release_version" ]]; then
    printf 'Build version differs from VERSION; reconfigure the project.\n' >&2
    exit 1
fi
mkdir -p -- "$appdir"
DESTDIR="$appdir" cmake --install "$build_dir" --prefix /usr

if [[ ${1:-} != --prepare-only ]]; then
    bundled_mmdr="$appdir/usr/libexec/mdgui/mmdr"
    if [[ -n ${MDGUI_MERMAID_EXECUTABLE:-} ]]; then
        mmdr_source=$(realpath -e -- "$MDGUI_MERMAID_EXECUTABLE")
        if [[ ! -x "$mmdr_source" ]]; then
            printf 'mmdr is not executable: %s\n' "$mmdr_source" >&2
            exit 1
        fi
    else
        fetchMmdr
        writeToolChecksums
        mmdr_source="$mmdr_tool"
    fi
    if [[ "$mmdr_source" != "$bundled_mmdr" ]]; then
        install -Dm755 -- "$mmdr_source" "$bundled_mmdr"
    fi
    install -Dm644 -- "$source_dir/docs/third-party/mmdr-LICENSE.txt" \
        "$appdir/usr/share/doc/mdgui/third-party/mmdr-LICENSE.txt"
    if ! diagram_svg=$(printf 'graph TD\nA-->B\n' | "$bundled_mmdr" --input -); then
        printf 'Bundled mmdr failed to render a test diagram.\n' >&2
        exit 1
    fi
    if [[ $diagram_svg != *'<svg'* ]]; then
        printf 'Bundled mmdr failed to render a test diagram.\n' >&2
        exit 1
    fi
fi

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
export QMAKE="$qmake_path"
export VERSION="$release_version"
export EXTRA_PLATFORM_PLUGINS
EXTRA_PLATFORM_PLUGINS=$(IFS=';'; printf '%s' "${platform_plugins[*]}")
"$linuxdeploy" --appdir "$appdir" \
    --executable "$appdir/usr/bin/mdgui" \
    --desktop-file "$appdir/usr/share/applications/mdgui.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/scalable/apps/mdgui.svg" \
    --plugin qt
"$appimagetool" --runtime-file "$runtime" \
    --mksquashfs-opt=-processors --mksquashfs-opt=1 \
    "$appdir" "$output_dir/MDGUI-$release_version-x86_64.AppImage"

shopt -s nullglob
images=("$output_dir"/*.AppImage)
if [[ ${#images[@]} -ne 1 ]]; then
    printf 'Expected one AppImage in %s, found %s\n' "$output_dir" "${#images[@]}" >&2
    exit 1
fi
printf 'AppImage: %s\n' "${images[0]}"
