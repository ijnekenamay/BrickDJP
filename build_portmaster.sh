#!/bin/bash
# Build script for Portmaster package (TrimUI Brick Pro)
# Run this on a Linux machine with aarch64 cross-compiler installed
# Or use GitHub Actions / Docker for cross-compilation

set -e

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${PROJECT_DIR}/build_arm64"
INSTALL_DIR="${PROJECT_DIR}/portmaster/djplayer"
TOOLCHAIN="${PROJECT_DIR}/toolchain/aarch64-linux-gnu.cmake"

echo "=== DJPlayer Portmaster Build ==="
echo "Project: ${PROJECT_DIR}"
echo "Build: ${BUILD_DIR}"
echo "Install: ${INSTALL_DIR}"

# Check for cross-compiler
if ! command -v aarch64-linux-gnu-g++ &> /dev/null; then
    echo "ERROR: aarch64-linux-gnu-g++ not found in PATH"
    echo "Install with: sudo apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu"
    echo "Or on MSYS2: pacman -S mingw-w64-ucrt-x86_64-aarch64-linux-gnu-toolchain"
    exit 1
fi

# Check for target libraries (need to be in sysroot)
SYSROOT="/ucrt64/aarch64-linux-gnu"
if [ ! -d "${SYSROOT}" ]; then
    echo "WARNING: Sysroot not found at ${SYSROOT}"
    echo "You may need to adjust CMAKE_SYSROOT in toolchain file"
fi

# Clean and create build directory
rm -rf "${BUILD_DIR}"
mkdir -p "${BUILD_DIR}"
cd "${BUILD_DIR}"

# Configure with toolchain
cmake \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" \
    -DTRIMUI_BRICK_PRO=ON \
    -DJPLAYER_ENABLE_DRM=ON \
    -DJPLAYER_ENABLE_ALSA=ON \
    -DJPLAYER_ENABLE_EVDEV=ON \
    -DJPLAYER_ENABLE_SDL2=OFF \
    -DBUILD_TESTING=OFF \
    -DCMAKE_BUILD_TYPE=Release \
    "${PROJECT_DIR}"

# Build
cmake --build . --config Release --parallel $(nproc)

# Create portmaster package structure
rm -rf "${INSTALL_DIR}"
mkdir -p "${INSTALL_DIR}"

# Copy binary
cp "${BUILD_DIR}/djplayer_target" "${INSTALL_DIR}/djplayer"

# Create portmaster control file
cat > "${INSTALL_DIR}/control.txt" << 'EOF'
title=DJPlayer
version=0.1.0
author=Your Name
desc=CDJ-3000 style DJ player for TrimUI Brick Pro
exe=djplayer
icon=icon.png
type=app
category=audio
EOF

# Create launch script
cat > "${INSTALL_DIR}/launch.sh" << 'EOF'
#!/bin/sh
# DJPlayer launch script for Portmaster

export SDL_VIDEODRIVER=KMSDRM
export SDL_KMSDRM_DEVICE_INDEX=0
export SDL_AUDIODRIVER=alsa

cd /mnt/SDCARD/Apps/djplayer
./djplayer --music-root /mnt/SDCARD/Music
EOF

chmod +x "${INSTALL_DIR}/launch.sh"

# Create placeholder icon (replace with actual icon)
# You can use any 256x256 PNG as icon.png
if [ ! -f "${INSTALL_DIR}/icon.png" ]; then
    # Create a simple placeholder using ImageMagick if available
    if command -v convert &> /dev/null; then
        convert -size 256x256 xc:#181818 -fill "#00D4AA" -draw "circle 128,128 128,20" \
                -font DejaVu-Sans -pointsize 48 -fill white -gravity center \
                -annotate +0+30 "DJ" "${INSTALL_DIR}/icon.png"
    else
        echo "NOTE: Create icon.png (256x256 PNG) in ${INSTALL_DIR}/"
    fi
fi

# Create portmaster zip
cd "${PROJECT_DIR}/portmaster"
zip -r djplayer-portmaster.zip djplayer/

echo ""
echo "=== Build Complete ==="
echo "Binary: ${BUILD_DIR}/djplayer_target"
echo "Package: ${PROJECT_DIR}/portmaster/djplayer-portmaster.zip"
echo ""
echo "To install on TrimUI Brick Pro:"
echo "1. Copy djplayer-portmaster.zip to /mnt/SDCARD/Ports/"
echo "2. Run Portmaster and install DJPlayer"
echo "3. Place music files in /mnt/SDCARD/Music/"
EOF
chmod +x build_portmaster.sh