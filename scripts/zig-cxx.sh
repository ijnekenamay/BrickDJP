#!/bin/sh
# Zig-based aarch64 C++ cross compiler wrapper (glibc ${DJPLAYER_GLIBC:-2.31}).
exec /opt/zig/zig c++ -target "aarch64-linux-gnu.${DJPLAYER_GLIBC:-2.31}" "$@"
