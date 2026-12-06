#!/bin/bash
set -euo pipefail

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
BUILD_DIR="$ROOT_DIR/build/portmaster"
STAGE_DIR="$BUILD_DIR/stage"
PACKAGE_DIR="$ROOT_DIR/brickdjp"
LIB_DIR="$STAGE_DIR/brickdjp/libs.aarch64"
GLIBC_BASELINE=2.31

if [ "$(uname -m)" != "aarch64" ]; then
    echo "Run this script in a Debian Bullseye ARM64 environment." >&2
    exit 1
fi
host_glibc=$(getconf GNU_LIBC_VERSION | awk '{print $2}')
if [ "$host_glibc" != "$GLIBC_BASELINE" ]; then
    echo "Expected glibc $GLIBC_BASELINE, found $host_glibc." >&2
    exit 1
fi
for command in cmake ninja g++ pkg-config readelf strip file zip ldconfig; do
    command -v "$command" >/dev/null || {
        echo "Required build tool not found: $command" >&2
        exit 1
    }
done

mkdir -p "$BUILD_DIR"
case "$STAGE_DIR" in
    "$ROOT_DIR"/build/portmaster/stage) ;;
    *) echo "Refusing unexpected staging path: $STAGE_DIR" >&2; exit 1 ;;
esac
rm -rf -- "$STAGE_DIR"
mkdir -p "$LIB_DIR" "$STAGE_DIR/brickdjp/assets/fonts" \
    "$STAGE_DIR/brickdjp/assets/icons" "$STAGE_DIR/brickdjp/conf" \
    "$STAGE_DIR/brickdjp/music" "$STAGE_DIR/brickdjp/scripts"

cmake -S "$ROOT_DIR" -B "$BUILD_DIR/cmake" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" \
    -DBUILD_TESTING=OFF \
    -DCMAKE_SKIP_RPATH=ON \
    -DBUILD_SHARED_LIBS=OFF \
    -DSOUNDSTRETCH=OFF \
    -DSOUNDTOUCH_DLL=OFF \
    -DBRICKDJP_ENABLE_ASAN_UBSAN=OFF \
    -DBRICKDJP_ENABLE_TSAN=OFF
cmake --build "$BUILD_DIR/cmake" --target brickdjp fdk-aac --parallel

cp "$BUILD_DIR/cmake/brickdjp" "$STAGE_DIR/brickdjp/brickdjp"
strip --strip-unneeded "$STAGE_DIR/brickdjp/brickdjp"
cp "$ROOT_DIR/assets/icons/"*.svg "$STAGE_DIR/brickdjp/assets/icons/"
cp "$ROOT_DIR/assets/fonts/BarlowCondensed-Light.ttf" \
    "$ROOT_DIR/assets/fonts/NotoSansJP-VF.ttf" \
    "$ROOT_DIR/assets/fonts/BarlowCondensed-OFL.txt" \
    "$ROOT_DIR/assets/fonts/OFL.txt" \
    "$ROOT_DIR/assets/fonts/REVISION" \
    "$STAGE_DIR/brickdjp/assets/fonts/"
cp -L "$BUILD_DIR/cmake/third_party/fdk-aac/libfdk-aac.so.2" "$LIB_DIR/libfdk-aac.so.2"
cp "$ROOT_DIR/third_party/fdk-aac/NOTICE" "$STAGE_DIR/brickdjp/FDK-AAC-NOTICE.txt"
cp "$ROOT_DIR/third_party/minimp4/LICENSE" "$STAGE_DIR/brickdjp/minimp4-LICENSE.txt"
cp "$ROOT_DIR/THIRD_PARTY_NOTICES" \
    "$STAGE_DIR/brickdjp/THIRD_PARTY_NOTICES"
cp "$ROOT_DIR/scripts/run-brickdjp.sh" \
    "$STAGE_DIR/brickdjp/scripts/run-brickdjp.sh"
cp "$ROOT_DIR/BrickDJP.sh" "$STAGE_DIR/BrickDJP.sh"
chmod 755 "$STAGE_DIR/BrickDJP.sh" \
    "$STAGE_DIR/brickdjp/brickdjp" \
    "$STAGE_DIR/brickdjp/scripts/run-brickdjp.sh"
: > "$STAGE_DIR/brickdjp/conf/.keep"

declare -A copied_libraries=()
bundle_needed() {
    local elf="$1"
    local needed source
    while IFS= read -r needed; do
        case "$needed" in
            libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|librt.so.1|\
            libresolv.so.2|libutil.so.1|libcrypt.so.1|ld-linux-aarch64.so.1|\
            libgcc_s.so.1|libstdc++.so.6|libSDL2-2.0.so.0)
                continue
                ;;
        esac
        [ -n "${copied_libraries[$needed]:-}" ] && continue
        copied_libraries["$needed"]=1
        if [ -e "$LIB_DIR/$needed" ]; then
            bundle_needed "$LIB_DIR/$needed"
            continue
        fi
        source=$(ldconfig -p | awk -v name="$needed" '$1 == name {print $NF; exit}')
        if [ -z "$source" ] || [ ! -f "$source" ]; then
            echo "Could not resolve runtime dependency: $needed" >&2
            return 1
        fi
        cp -pL "$source" "$LIB_DIR/$needed"
        bundle_needed "$LIB_DIR/$needed"
    done < <(readelf -d "$elf" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\].*/\1/p')
}
bundle_needed "$STAGE_DIR/brickdjp/brickdjp"

max_glibc_for() {
    local versions
    versions=$(readelf --version-info "$1" |
        grep -oE 'GLIBC_[0-9]+(\.[0-9]+)+' | sort -Vu || true)
    if [ -n "$versions" ]; then
        printf '%s\n' "$versions" | tail -n 1 | sed 's/^GLIBC_//'
    else
        printf '0.0\n'
    fi
}
max_glibc=$(max_glibc_for "$STAGE_DIR/brickdjp/brickdjp")
if dpkg --compare-versions "$max_glibc" gt "$GLIBC_BASELINE"; then
    echo "Binary needs GLIBC_$max_glibc, newer than $GLIBC_BASELINE." >&2
    exit 1
fi

cat > "$STAGE_DIR/brickdjp/port.json" <<EOF
{
  "version": 4,
  "name": "BrickDJP.zip",
  "items": ["BrickDJP.sh", "brickdjp"],
  "items_opt": [],
  "attr": {
    "title": "BrickDJP",
    "porter": ["ijnekenamay"],
    "desc": "A controller-first DJ deck for Knulli and Trimui Brick Pro.",
    "desc_md": null,
    "inst": "Game files are included. Add tracks to brickdjp/music or browse /userdata/music.",
    "inst_md": null,
    "genres": ["music"],
    "image": null,
    "rtr": true,
    "exp": false,
    "runtime": [],
    "store": [],
    "availability": "full",
    "reqs": [],
    "arch": ["aarch64"],
    "min_glibc": "$max_glibc"
  }
}
EOF
cat > "$STAGE_DIR/brickdjp/gameinfo.xml" <<'EOF'
<?xml version="1.0" encoding="utf-8"?>
<gameList>
  <game>
    <path>./BrickDJP.sh</path>
    <name>BrickDJP</name>
    <desc>A controller-first DJ deck for Knulli and Trimui Brick Pro.</desc>
    <releasedate>20261204T000000</releasedate>
    <developer>ijnekenamay</developer>
    <publisher>ijnekenamay</publisher>
    <genre>Music</genre>
  </game>
</gameList>
EOF
cat > "$STAGE_DIR/brickdjp/README.md" <<EOF
# BrickDJP PortMaster package

This package targets Knulli / Trimui Brick Pro on AArch64 and glibc $GLIBC_BASELINE.
The SDL2 runtime is supplied by the firmware; SDL2_ttf and required non-firmware
libraries are stored in \`libs.aarch64/\`.

Put music in \`brickdjp/music/\`. If \`/userdata/music\` exists, the launcher
adds it as \`UserdataMusic\` in the browser. Session state is saved under
\`brickdjp/conf/\`. Hold controller Start + Select for 1.5 seconds to quit.
Select cycles the tempo range (±6, ±10, ±16, WIDE); the last range is restored.
Function+Start / Function+Select switch the UI theme (12 themes, saved).
BPM is set by tapping X (not auto-detected; unset tracks show "----"). Function+X / Y
= BPM x2 / ÷2, Function+L / R = BPM ±0.01 (hold for ±0.1),
Function+D-pad Left / Right = grid ±1 ms (hold for ±10 ms),
Function+B held 1 s = clear BPM. BPM is stored per track in \`conf/bpm-cache/\`.
L2+face buttons store or trigger Hot Cues; Function+L2+face deletes them.
R2 tap cycles loop IN / OUT / EXIT / RELOOP. Right stick up/down changes loop length,
left/right selects beat-jump length; R3 switches the Hot Cue page.
Supported formats: WAV, MP3, FLAC, M4A (AAC-LC / HE-AAC) and AAC (ADTS).
AAC decoding uses the dynamically linked \`libs.aarch64/libfdk-aac.so.2\`.

The package uses the bundled Barlow Condensed and Noto Sans JP fonts. Their
license files are in \`assets/fonts/\`; additional notices are in
\`THIRD_PARTY_NOTICES\`.

Startup diagnostics are saved in \`brickdjp/log.txt\`. The previous launch
is kept in \`brickdjp/log.txt.previous\`. If the package directory is missing,
look for \`BrickDJP.log.txt\` next to the launcher.
On the \`mali\` video driver the app tries software rendering first. Set
\`SDL_RENDER_DRIVER\` to select another renderer for troubleshooting.
EOF

echo "file:"
file "$STAGE_DIR/brickdjp/brickdjp"
echo "NEEDED and runtime classification:"
for elf in "$STAGE_DIR/brickdjp/brickdjp" "$LIB_DIR"/*.so*; do
    [ -f "$elf" ] || continue
    while IFS= read -r needed; do
        case "$needed" in
            libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|librt.so.1|\
            libresolv.so.2|libutil.so.1|libcrypt.so.1|ld-linux-aarch64.so.1|\
            libgcc_s.so.1|libstdc++.so.6|libSDL2-2.0.so.0)
                category="firmware standard"
                ;;
            *)
                if [ -f "$LIB_DIR/$needed" ]; then
                    category="bundled"
                else
                    category="要確認"
                fi
                ;;
        esac
        printf '  %s: %s (%s)\n' "$(basename "$elf")" "$needed" "$category"
    done < <(readelf -d "$elf" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\].*/\1/p')
done
echo "Maximum required GLIBC: $max_glibc"

mkdir -p "$PACKAGE_DIR"
cp -a "$STAGE_DIR/brickdjp/." "$PACKAGE_DIR/"
cp "$STAGE_DIR/BrickDJP.sh" "$ROOT_DIR/BrickDJP.sh"
chmod 755 "$ROOT_DIR/BrickDJP.sh"
rm -f -- "$BUILD_DIR/BrickDJP.zip"
(cd "$STAGE_DIR" && zip -r -9 -X "$BUILD_DIR/BrickDJP.zip" BrickDJP.sh brickdjp)
mv -f -- "$BUILD_DIR/BrickDJP.zip" "$ROOT_DIR/BrickDJP.zip"
echo "Package contents:"
unzip -l "$ROOT_DIR/BrickDJP.zip"
echo "Launcher mode:"
stat -c '%A %a %n' "$ROOT_DIR/BrickDJP.sh"
