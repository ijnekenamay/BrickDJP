#!/usr/bin/env bash
# Build a PortMaster package directory + zip from a target binary.
#
# Usage: scripts/make_port_package.sh <path-to-djplayer-binary> [out-dir]
#
# Produces <out-dir>/djplayer-portmaster.zip containing:
#   djplayer.sh          (main PortMaster launch script, external)
#   djplayer/            (application folder)
#     djplayer           (aarch64 binary)
#     control.txt
#     launch.sh
#     icon.png
#   port.json
#   gameinfo.xml
set -euo pipefail

BIN="${1:?usage: make_port_package.sh <djplayer-binary> [out-dir]}"
OUT="${2:-dist}"
VERSION="0.1.0"

[[ -f "$BIN" ]] || { echo "binary not found: $BIN" >&2; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/djplayer"

install -m 0755 "$BIN" "$OUT/djplayer/djplayer"

cat > "$OUT/djplayer/control.txt" <<'EOF'
title=DJPlayer
version=0.1.0
author=Your Name
desc=CDJ-3000 style DJ player for TrimUI Brick Pro
exe=djplayer
icon=icon.png
type=app
category=audio
EOF

cat > "$OUT/djplayer/launch.sh" <<'EOF'
#!/bin/sh
# Minimal launcher for direct execution (fallback).
DIR="$(cd "$(dirname "$0")" && pwd)"
export SDL_VIDEODRIVER=KMSDRM
export SDL_KMSDRM_DEVICE_INDEX=0
export SDL_AUDIODRIVER=alsa
exec "$DIR/djplayer" --music-root /mnt/SDCARD/Music
EOF
chmod 0755 "$OUT/djplayer/launch.sh"

cat > "$OUT/djplayer.sh" <<'EOF'
#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/djplayer"
CONFDIR="$GAMEDIR/conf"
mkdir -p "$CONFDIR"
cd "$GAMEDIR" || exit 1

# Timestamped log of everything (stdout+stderr).
if command -v ts >/dev/null 2>&1; then
  exec > >(ts '[%Y-%m-%d %H:%M:%S]' | tee "$GAMEDIR/log.txt") 2>&1
else
  exec > >(tee "$GAMEDIR/log.txt") 2>&1
fi

echo "=== DJPlayer Launch ==="
echo "GAMEDIR=$GAMEDIR"
echo "CFW_NAME=$CFW_NAME"
echo "DEVICE_ARCH=$DEVICE_ARCH"
echo "PWD=$(pwd)"

export XDG_DATA_HOME="$CONFDIR"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export SDL_VIDEODRIVER=KMSDRM
export SDL_KMSDRM_DEVICE_INDEX=0
export SDL_AUDIODRIVER=alsa

echo "--- /dev/dri ---"
ls -la /dev/dri/ 2>&1 || echo "no /dev/dri"
echo "--- /proc/asound/cards ---"
cat /proc/asound/cards 2>&1 || echo "no asound cards"
echo "--- binary ---"
ls -la ./djplayer 2>&1 || true

if [ ! -f "./djplayer" ]; then
  echo "ERROR: ./djplayer not found"
  pm_finish
  exit 1
fi
[ -x "./djplayer" ] || chmod +x "./djplayer"

echo "--- starting gptokeyb ---"
if [ -x "${controlfolder}/gptokeyb" ] && [ -f "./djplayer.gptk" ]; then
  $GPTOKEYB "djplayer" -c "./djplayer.gptk" &
  GPTOKEYB_PID=$!
  echo "gptokeyb PID=$GPTOKEYB_PID"
fi

pm_platform_helper "$GAMEDIR/djplayer"
echo "--- starting djplayer ---"
"./djplayer" --music-root /mnt/SDCARD/Music
RC=$?
echo "djplayer exited with code $RC"

[ -n "${GPTOKEYB_PID:-}" ] && kill "$GPTOKEYB_PID" 2>/dev/null
pm_finish
echo "=== DJPlayer Launch End ==="
exit $RC
EOF
chmod 0755 "$OUT/djplayer.sh"

cat > "$OUT/port.json" <<EOF
{
    "version": 4,
    "name": "djplayer-portmaster.zip",
    "items": [
        "djplayer.sh",
        "djplayer"
    ],
    "items_opt": [],
    "attr": {
        "title": "DJPlayer",
        "porter": ["Your Name"],
        "desc": "CDJ-3000 style DJ player for TrimUI Brick Pro",
        "desc_md": null,
        "inst": "Ready to run - place music files in /mnt/SDCARD/Music/",
        "inst_md": null,
        "genres": ["audio", "music"],
        "image": null,
        "rtr": true,
        "exp": false,
        "runtime": null,
        "min_glibc": "2.31",
        "reqs": [],
        "arch": ["aarch64"]
    }
}
EOF

cat > "$OUT/gameinfo.xml" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<gameinfo>
    <title>DJPlayer</title>
    <description>CDJ-3000 style DJ player for TrimUI Brick Pro</description>
    <version>$VERSION</version>
    <developer>Your Name</developer>
    <genre>Audio/Music</genre>
    <release_date>2026</release_date>
    <platform>TrimUI Brick Pro</platform>
    <players>1</players>
    <rating>Everyone</rating>
    <executable>djplayer.sh</executable>
    <icon>djplayer/icon.png</icon>
</gameinfo>
EOF

# Icon: generate a 256x256 solid PNG with python (no ImageMagick dependency).
if command -v python3 >/dev/null 2>&1; then
python3 - "$OUT/djplayer/icon.png" <<'PY'
import struct, sys, zlib
path = sys.argv[1]
w = h = 256
# simple vertical gradient teal -> dark
raw = bytearray()
for y in range(h):
    raw.append(0)  # filter type 0
    t = y / (h - 1)
    r = int(0x00 * (1 - t) + 0x18 * t)
    g = int(0xd4 * (1 - t) + 0x18 * t)
    b = int(0xaa * (1 - t) + 0x18 * t)
    for x in range(w):
        raw += bytes((r, g, b))
def chunk(tag, data):
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))
png = b"\x89PNG\r\n\x1a\n"
png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
png += chunk(b"IEND", b"")
open(path, "wb").write(png)
PY
else
  echo "python3 not found; skipping icon" >&2
fi

( cd "$OUT" && rm -f djplayer-portmaster.zip && zip -r -q djplayer-portmaster.zip djplayer.sh djplayer port.json gameinfo.xml )
echo "Package: $OUT/djplayer-portmaster.zip"
