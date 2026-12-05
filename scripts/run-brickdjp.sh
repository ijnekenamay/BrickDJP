#!/bin/sh
set -u

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd) || exit 1
app=${BRICKDJP_EXECUTABLE:-"$script_dir/brickdjp"}
if [ ! -x "$app" ] && [ -x "$script_dir/build/brickdjp" ]; then
    app="$script_dir/build/brickdjp"
fi
if [ ! -x "$app" ]; then
    printf 'BrickDJP executable not found: %s\n' "$app" >&2
    exit 127
fi

cd "$script_dir" || exit 1
restarts=0
while :; do
    printf 'Starting application (attempt %s/4): %s\n' "$((restarts + 1))" "$app"
    "$app" "$@"
    status=$?
    printf 'Application exited with status %s\n' "$status"
    if [ "$status" -eq 0 ]; then
        exit 0
    fi
    if [ "$restarts" -ge 3 ]; then
        printf 'BrickDJP failed after 3 automatic restarts (exit %s)\n' "$status" >&2
        exit "$status"
    fi
    restarts=$((restarts + 1))
    printf 'BrickDJP exited with %s; restarting (%s/3)\n' "$status" "$restarts" >&2
    sleep 1
done
