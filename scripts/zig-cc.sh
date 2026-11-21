#!/bin/sh
# Zig-based aarch64 C cross compiler wrapper (glibc ${DJPLAYER_GLIBC:-2.31}).
exec /opt/zig/zig cc -target "aarch64-linux-gnu.${DJPLAYER_GLIBC:-2.31}" "$@"
