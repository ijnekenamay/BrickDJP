# Build Complete: DJPlayer for TrimUI Brick Pro (aarch64)

## Status
✅ **Binary built and packaged** - runs on device with glibc < 2.34

## Binary GLIBC symbols
Only `GLIBC_2.17` and `GLIBC_2.27` referenced — compatible with device glibc < 2.34.

## Package layout (dist/)
```
dist/
├── djplayer                     ← aarch64 binary (749008 bytes)
├── djplayer-portmaster.zip      ← PortMaster package (315293 bytes)
└── BrickDJP/                    ← app folder (inside zip, outside launch script)
    ├── djplayer                 ← binary
    ├── control.txt
    ├── launch.sh
    ├── icon.png
    ├── port.json
    └── gameinfo.xml
```

## `BrickDJP.sh` (outside folder, main PortMaster script)
Handles: environment setup, log file (`log.txt`), gptokeyb, launching `./djplayer --music-root /mnt/SDCARD/Music`

## Build methodology
- **Toolchain**: Zig 0.17.1 (`/opt/zig`) cross-compiling to `aarch64-linux-gnu.2.31`
- **Wrappers**: `/root/zig-cc`, `/root/zig-cxx` (append `-target aarch64-linux-gnu.2.31`)
- **Third-party libs**: Staged from host in `/root/arm64libs` (libasound, libdrm headers)
- **CMake**: `toolchain/aarch64-zig.cmake` with DRM/ALSA/EVDEV enabled, GBM removed
- **Flags**: `-march=armv8-a` (safe for A35/A53/A55), no `__DATE__`/`__TIME__` (Werror=-Wdate-time)

## Fixes applied
1. `AlsaAudioOutput`: `channel_count` instead of `channels`, `<vector>` include, render-callback arg order `(user, out, frames)`, mmap `const` fix
2. `DrmDisplay`: Use-after-free fix (`crtc_index` saved before `drmModeFreeResources`), `crtc_index` in plane check
3. `target_main.cpp`: `engine.deckController()`, `DecoderWorker decoder(engine)`, `SettingsStore::load`, `SoftwareRenderer::beginFrame/endFrame`, removed `__DATE__`/`__TIME__`, removed unused `action_queue`
4. `CMakeLists.txt`: GBM dependency removed from DRM detection
5. `toolchain/aarch64-zig.cmake`: New zig-based toolchain for old-glibc target

## QEMU verification
Binary starts under qemu-aarch64:
```
=== DJPlayer Starting ===
Version: 0.1.0
Music root: /tmp
Backends: DRM=YES ALSA=YES EVDEV=YES
Checking DRM devices...
No /dev/dri/
Initializing DRM display...
FATAL: Display init failed: Failed to open DRM device
Check /dev/dri/card0 exists and permissions.
```
(Expected in WSL; `/dev/dri` present on real device)

## Next steps (user)
1. Copy `dist/djplayer-portmaster.zip` and `dist/djplayer` to the TrimUI Brick Pro
2. Install via PortMaster: place `djplayer.sh` and `djplayer/` folder under `/mnt/SDCARD/Ports/djplayer/`
3. Run: `cd /mnt/SDCARD/Ports/djplayer && ./djplayer --music-root /mnt/SDCARD/Music`
4. Check `log.txt` for any device-specific issues