#!/bin/bash

GAMEDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
PORTDIR="$GAMEDIR/brickdjp"
if [ -d "$PORTDIR" ]; then
    log="$PORTDIR/log.txt"
else
    log="$GAMEDIR/BrickDJP.log.txt"
fi
if [ -f "$log" ]; then
    mv -f -- "$log" "$log.previous" || {
        printf 'Cannot rotate startup log: %s\n' "$log" >&2
        exit 1
    }
fi
if ! exec >>"$log" 2>&1; then
    printf 'Cannot write startup log: %s\n' "$log" >&2
    exit 1
fi
printf '\n=== BrickDJP startup %s ===\n' "$(date 2>/dev/null)"
printf 'Launcher: %s\nPackage directory: %s\n' "$0" "$PORTDIR"
printf 'System: '; uname -a
printf 'Runtime: '; getconf GNU_LIBC_VERSION 2>&1 || true
printf 'Log: %s\n' "$log"

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -n "${BRICKDJP_CONTROL_DIR:-}" ]; then
    controlfolder="$BRICKDJP_CONTROL_DIR"
elif [ -d "/PortMaster/" ]; then
    controlfolder="/PortMaster"
elif [ -d "/opt/system/Tools/PortMaster/" ]; then
    controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
    controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
    controlfolder="$XDG_DATA_HOME/PortMaster"
else
    controlfolder="/roms/ports/PortMaster"
fi

pm_finish() { :; }
pm_platform_helper() { :; }
finish() {
    local status=$?
    trap - EXIT
    printf 'Launcher exit status: %s\n' "$status"
    pm_finish
    exit "$status"
}
trap finish EXIT
printf 'PortMaster control directory: %s\n' "$controlfolder"
if [ -f "$controlfolder/control.txt" ]; then
    if ! source "$controlfolder/control.txt"; then
        printf 'Failed to load PortMaster control.txt\n' >&2
        exit 1
    fi
else
    printf 'PortMaster control.txt not found under %s\n' "$controlfolder" >&2
    exit 1
fi
if [ -n "${CFW_NAME:-}" ] && [ -f "$controlfolder/mod_${CFW_NAME}.txt" ]; then
    if ! source "$controlfolder/mod_${CFW_NAME}.txt"; then
        printf 'Failed to load firmware settings for %s\n' "$CFW_NAME" >&2
        exit 1
    fi
fi
if ! declare -F get_controls >/dev/null 2>&1; then
    get_controls() { :; }
fi
if ! get_controls; then
    printf 'Warning: PortMaster controller configuration failed\n' >&2
fi

printf 'Firmware: %s; device: %s; architecture: %s\n' \
    "${CFW_NAME:-unknown}" "${DEVICE:-unknown}" "${DEVICE_ARCH:-unknown}"
if [ ! -x "$PORTDIR/brickdjp" ]; then
    printf 'BrickDJP binary not found: %s\n' "$PORTDIR/brickdjp" >&2
    exit 127
fi

mkdir -p "$PORTDIR/conf" "$PORTDIR/music" || exit 1
export XDG_STATE_HOME="$PORTDIR/conf"
export LD_LIBRARY_PATH="$PORTDIR/libs.aarch64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [ -n "${sdl_controllerconfig:-}" ]; then
    export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
fi
printf 'LD_LIBRARY_PATH: %s\n' "$LD_LIBRARY_PATH"
printf 'SDL drivers: video=%s audio=%s\n' \
    "${SDL_VIDEODRIVER:-auto}" "${SDL_AUDIODRIVER:-auto}"
if command -v ldd >/dev/null 2>&1; then
    printf 'Dynamic dependencies:\n'
    ldd "$PORTDIR/brickdjp" 2>&1 || printf 'Dependency inspection failed\n'
else
    printf 'Dependency inspection unavailable: ldd not found\n'
fi

music_root="$PORTDIR/music"
if [ -d /userdata/music ]; then
    external_music="$PORTDIR/music/UserdataMusic"
    if [ -L "$external_music" ] && [ ! -e "$external_music" ]; then
        rm -f -- "$external_music"
    fi
    if [ ! -e "$external_music" ]; then
        if ! ln -s /userdata/music "$external_music"; then
            printf 'Could not link /userdata/music; using it as the browser root.\n' >&2
            music_root="/userdata/music"
        fi
    elif [ ! -d "$external_music" ]; then
        music_root="/userdata/music"
    fi
fi

printf 'Music directory: %s\n' "$music_root"
if declare -F pm_platform_helper >/dev/null 2>&1; then
    pm_platform_helper "$PORTDIR/brickdjp"
fi
printf 'Starting restart supervisor\n'
"$PORTDIR/scripts/run-brickdjp.sh" "$music_root"
exit $?
