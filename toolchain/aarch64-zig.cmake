# Toolchain file using Zig as the cross compiler.
#
# Zig bundles a glibc-compatible libc and its own libc++, so we can target an
# older glibc (2.31) than the build host and avoid pulling in newer glibc
# symbol versions. This is what makes the binary run on the TrimUI Brick Pro
# firmware (glibc < 2.34).
#
# Requirements:
#   - zig installed (e.g. /opt/zig/zig)
#   - wrapper scripts zig-cc / zig-cxx that append the -target triple
#   - aarch64 libasound + libdrm staged in DJPLAYER_TARGET_LIBS
#
# Usage:
#   cmake -DCMAKE_TOOLCHAIN_FILE=toolchain/aarch64-zig.cmake \
#         -DDJPLAYER_TARGET_LIBS=/root/arm64libs -B build_zig -S .
#
# The glibc version can be overridden with -DDJPLAYER_GLIBC=2.31 (the wrapper
# scripts read DJPLAYER_GLIBC from the environment at configure time).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

# Wrapper scripts (zig cc / zig c++ with the aarch64 target).
if(NOT DEFINED DJPLAYER_ZIG_CC)
  set(DJPLAYER_ZIG_CC "/root/zig-cc")
endif()
if(NOT DEFINED DJPLAYER_ZIG_CXX)
  set(DJPLAYER_ZIG_CXX "/root/zig-cxx")
endif()

set(CMAKE_C_COMPILER "${DJPLAYER_ZIG_CC}")
set(CMAKE_CXX_COMPILER "${DJPLAYER_ZIG_CXX}")

# Staged aarch64 third-party headers/libs (libasound, libdrm).
if(NOT DEFINED DJPLAYER_TARGET_LIBS)
  set(DJPLAYER_TARGET_LIBS "/root/arm64libs")
endif()

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -isystem ${DJPLAYER_TARGET_LIBS}/include -isystem ${DJPLAYER_TARGET_LIBS}/include/libdrm" CACHE STRING "")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -isystem ${DJPLAYER_TARGET_LIBS}/include -isystem ${DJPLAYER_TARGET_LIBS}/include/libdrm" CACHE STRING "")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -L${DJPLAYER_TARGET_LIBS}/lib -Wl,-rpath-link,${DJPLAYER_TARGET_LIBS}/lib -Wl,--allow-shlib-undefined" CACHE STRING "")

set(CMAKE_LIBRARY_PATH "${DJPLAYER_TARGET_LIBS}/lib" CACHE PATH "")
set(CMAKE_INCLUDE_PATH "${DJPLAYER_TARGET_LIBS}/include" CACHE PATH "")

# Build configuration for the target.
set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)
set(DJPLAYER_ENABLE_SDL2 OFF CACHE BOOL "Enable SDL2 host simulator" FORCE)
set(DJPLAYER_ENABLE_DRM ON CACHE BOOL "Enable DRM/KMS display backend" FORCE)
set(DJPLAYER_ENABLE_ALSA ON CACHE BOOL "Enable ALSA audio backend" FORCE)
set(DJPLAYER_ENABLE_EVDEV ON CACHE BOOL "Enable evdev input backend" FORCE)
set(TRIMUI_BRICK_PRO ON CACHE BOOL "TrimUI Brick Pro target" FORCE)
