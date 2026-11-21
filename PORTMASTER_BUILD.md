# Portmaster Build Guide for TrimUI Brick Pro

## Overview

This guide explains how to build DJPlayer for the TrimUI Brick Pro handheld using Portmaster.
The target platform is ARM64 (aarch64) Linux with:
- **Display**: DRM/KMS (720x480)
- **Audio**: ALSA
- **Input**: evdev

## Prerequisites

### On Linux (Recommended)
```bash
sudo apt update
sudo apt install -y \
  gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
  libdrm-dev:arm64 libgbm-dev:arm64 \
  libasound2-dev:arm64 \
  linux-libc-dev:arm64 \
  cmake ninja-build zip imagemagick
```

### On Windows (MSYS2 UCRT64)
```bash
pacman -S \
  mingw-w64-ucrt-x86_64-aarch64-linux-gnu-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  zip imagemagick
```

## Quick Build

```bash
# Make script executable
chmod +x build_portmaster.sh

# Run build
./build_portmaster.sh
```

This will:
1. Cross-compile for aarch64
2. Create Portmaster package structure
3. Generate `djplayer-portmaster.zip` in `portmaster/`

## Manual Build Steps

```bash
# Configure
cmake \
  -DCMAKE_TOOLCHAIN_FILE=toolchain/aarch64-linux-gnu.cmake \
  -DTRIMUI_BRICK_PRO=ON \
  -DJPLAYER_ENABLE_DRM=ON \
  -DJPLAYER_ENABLE_ALSA=ON \
  -DJPLAYER_ENABLE_EVDEV=ON \
  -DJPLAYER_ENABLE_SDL2=OFF \
  -DBUILD_TESTING=OFF \
  -DCMAKE_BUILD_TYPE=Release \
  -B build_arm64 \
  -S .

# Build
cmake --build build_arm64 --config Release --parallel

# Binary location
ls -la build_arm64/djplayer_target
```

## Installing on TrimUI Brick Pro

1. Copy `djplayer-portmaster.zip` to `/mnt/SDCARD/Ports/` on the device
2. Open Portmaster app
3. Select "Install" → "DJPlayer"
4. Place music files in `/mnt/SDCARD/Music/`
5. Launch DJPlayer from Portmaster or the app menu

## Music Library Structure

```
/mnt/SDCARD/Music/
├── Artist 1/
│   ├── Album 1/
│   │   ├── 01 Track.wav
│   │   └── 02 Track.flac
│   └── Album 2/
├── Artist 2/
└── ...
```

Supported formats: WAV, MP3, FLAC (via DecoderWorker)

## Controls (TrimUI Brick Pro)

| Button | Deck Mode | Browse Mode |
|--------|-----------|-------------|
| A | Play/Pause | Enter/Load (double) |
| B | Cue | Back/Up (long=root) |
| X | Master Tempo | Toggle INFO |
| Y | Jog Mode | Toggle Audio Filter |
| L1 | Tempo Reset | Cycle Sort |
| R1 | Reloop/Exit | - |
| L2 | Loop Layer | - |
| R2 | Jump Layer | - |
| Start | Browse | Back to Deck |
| Select | Slip/Quantize | Font Size |
| D-Pad | Tempo/Search | Navigate |
| Left Stick | Zoom | - |
| Right Stick | Jog/Scrub | - |
| Select (long) | - | Jump Mode (Alpha/Page) |

## GitHub Actions CI/CD

The repository includes `.github/workflows/build-portmaster.yml` for automated builds:

- Triggers on push to main and version tags
- Cross-compiles on Ubuntu runners
- Uploads `djplayer-portmaster.zip` as artifact
- Creates GitHub Release on version tags

To enable:
1. Push to GitHub
2. Enable Actions in repository settings
3. Tag a release: `git tag v0.1.0 && git push --tags`

## Troubleshooting

### Cross-compiler not found
```bash
# Check installation
aarch64-linux-gnu-g++ --version

# Fix PATH if needed
export PATH="/usr/bin:$PATH"
```

### Missing target libraries
The toolchain expects libraries in `/ucrt64/aarch64-linux-gnu` (MSYS2) or `/usr/aarch64-linux-gnu` (Linux).
Adjust `CMAKE_SYSROOT` in `toolchain/aarch64-linux-gnu.cmake` if needed.

### DRM device permission
On device, ensure user has access to `/dev/dri/*`:
```bash
sudo usermod -a -G video $USER
# Reboot or re-login
```

### Audio not working
Check ALSA device:
```bash
aplay -L  # List devices
# Try: hw:0,0 or default
```

### Input not detected
Check evdev devices:
```bash
ls -la /dev/input/
cat /proc/bus/input/devices
# Ensure gamepad has EV_KEY and EV_ABS
```

## Portmaster Package Structure

```
djplayer-portmaster.zip
└── djplayer/
    ├── djplayer          # Executable (aarch64 ELF)
    ├── launch.sh         # Launch script
    ├── control.txt       # Portmaster metadata
    └── icon.png          # 256x256 PNG icon
```

## Customization

### Change Music Root
Edit `launch.sh` or pass `--music-root /path/to/music` at launch.

### Screen Resolution
The Brick Pro is 720x480. For other devices, update:
- `toolchain/aarch64-linux-gnu.cmake`: `TARGET_SCREEN_WIDTH/HEIGHT`
- `src/app/target_main.cpp`: `DrmDisplayConfig` width/height

### Button Mapping
Adjust `src/platform/evdev/EvdevInput.cpp` `mapKeyCode()` for different controllers.

## License

MIT License - See LICENSE file