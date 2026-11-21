# Toolchain file for cross-compiling to TrimUI Brick Pro (aarch64 Linux)
# Usage: cmake -DCMAKE_TOOLCHAIN_FILE=toolchain/aarch64-linux-gnu.cmake -B build_arm64

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

# Cross-compiler paths (adjust based on your toolchain installation)
# On Windows with MSYS2 UCRT64: pacman -S mingw-w64-ucrt-x86_64-aarch64-linux-gnu-toolchain
# On Linux: apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

# Sysroot path (where target libraries/headers are).
# Can be overridden via -DCMAKE_SYSROOT=/path/to/sysroot.
# On MSYS2: /ucrt64/aarch64-linux-gnu
# On Linux:   leave unset so the cross compiler's built-in multiarch paths
#             (/usr/aarch64-linux-gnu and /usr/lib/aarch64-linux-gnu) are used.
if(NOT CMAKE_SYSROOT)
  if(EXISTS "/ucrt64/aarch64-linux-gnu")
    set(CMAKE_SYSROOT "/ucrt64/aarch64-linux-gnu" CACHE PATH "Target sysroot")
  endif()
endif()

# Search paths for libraries/headers in the sysroot only (when set).
if(CMAKE_SYSROOT)
  set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
  set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
  set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
  set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
  set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
endif()

# Compiler flags: use a baseline ARMv8-A target so the binary runs on all
# TrimUI/allwinner variants (Cortex-A35/A53/A55). Do not force a specific
# -mcpu, which could emit instructions unsupported by the device CPU.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -march=armv8-a" CACHE STRING "")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -march=armv8-a" CACHE STRING "")

# Linker flags. Link the C++ runtime statically so the binary does not depend
# on a matching libstdc++ being present on the device.
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--as-needed -Wl,-z,relro,-z,now -static-libstdc++ -static-libgcc" CACHE STRING "")

# Build type
set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)

# Disable tests for cross-compilation
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)

# Disable SDL2 host simulator for target build
set(DJPLAYER_ENABLE_SDL2 OFF CACHE BOOL "Enable SDL2 host simulator" FORCE)

# Enable DRM/KMS, ALSA, evdev backends for target
set(DJPLAYER_ENABLE_DRM ON CACHE BOOL "Enable DRM/KMS display backend" FORCE)
set(DJPLAYER_ENABLE_ALSA ON CACHE BOOL "Enable ALSA audio backend" FORCE)
set(DJPLAYER_ENABLE_EVDEV ON CACHE BOOL "Enable evdev input backend" FORCE)

# Target-specific options
set(TRIMUI_BRICK_PRO ON CACHE BOOL "TrimUI Brick Pro target" FORCE)
set(TARGET_SCREEN_WIDTH 720 CACHE INTERNAL "Screen width")
set(TARGET_SCREEN_HEIGHT 480 CACHE INTERNAL "Screen height")
set(TARGET_SCREEN_DPI 170 CACHE INTERNAL "Screen DPI")