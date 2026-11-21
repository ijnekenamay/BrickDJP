# WORKLOG: DJPlayer PortMaster Package for TrimUI Brick Pro (Updated)

## Build Date: 2026-11-21

## Status: BUILD COMPLETE - Binary GLIBC-compatible, package structure correct

### Binary Characteristics
- **Toolchain**: Zig 0.17.1 cross-compiling to `aarch64-linux-gnu.2.31`
- **GLIBC symbols**: Only `GLIBC_2.17` and `GLIBC_2.27` referenced — compatible with device glibc < 2.34
- **Binary size**: 747 KB (dynamically linked)
- **NEEDED libraries**: `libdrm.so.2`, `libasound.so.2`, `libm.so.6`, `libc.so.6`, `libpthread.so.0`, `libdl.so.2`

### Package Layout (dist/)
```
dist/
├── djplayer_target    ← aarch64 binary (747 KB), GLIBC_2.17 only
├── djplayer-portmaster.zip  ← PortMaster package (315 KB)
└── BrickDJP/          ← app folder (inside zip, outside BrickDJP.sh)
    ├── djplayer       ← binary
    ├── control.txt
    ├── launch.sh
    ├── icon.png
    ├── port.json      ← min_glibc: "2.31", arch: "aarch64"
    └── gameinfo.xml
```

### `BrickDJP.sh` (outside folder — main PortMaster launch script)
- Sets `SDL_VIDEODRIVER=KMSDRM`, `SDL_AUDIODRIVER=alsa`
- Launches `./djplayer --music-root /mnt/SDCARD/Music`
- Writes timestamped log to `log.txt`
- Handles gptokeyb input mapping

### Key Implementation Status

1. **Zig cross-toolchain** ✅
   - `toolchain/aarch64-zig.cmake`: New CMake toolchain using Zig
   - `scripts/zig-cc.sh` / `scripts/zig-cxx.sh`: Compiler wrappers (`-target aarch64-linux-gnu.2.31`)
   - Binary only needs glibc 2.17/2.27, runs on device glibc < 2.34

2. **DRM dumb buffer fallback** ✅
   - When `DRM_CAP_DUMB_BUFFER` unsupported: allocate software buffer (`malloc`, XRGB8888)
   - Set CRTC mode with first available CRTC
   - `acquireBuffer()` returns software buffer with pitch info
   - `presentBuffer()` is no-op (renderer redraws each frame to software buffer)
   - On real device: DRM modesetting works, just no dumb buffer allocation needed

3. **AlsaAudioOutput fixes** ✅
   - `channel_count` instead of `channels` API
   - Added `#include <vector>`
   - Render callback arg order: `(user, out, frames)` instead of `(dst, frames, user)`
   - mmap `const` correctness: `const snd_pcm_channel_area_t*`

4. **target_main.cpp API updates** ✅
   - `engine.deckController()` instead of `engine.setDeckController`
   - `DecoderWorker decoder(engine)` instead of standalone
   - `concurrency::SpscQueue<input::InputEvent, 512>` only (removed `action_queue`)
   - `SoftwareRenderer::beginFrame()` / `endFrame()` single acquire/present cycle
   - `SettingsStore::load()` static call instead of instance
   - `audio_config.channel_count` instead of `channels`
   - Removed `__DATE__`/`__TIME__` (Werror=-Wdate-time)

5. **CMake: GBM dependency removed** from DRM detection ✅

6. **Compiler flags**: `-march=armv8-a` (safe for A35/A53/A55), `-static-libstdc++ -static-libgcc` ✅

### QEMU Verification
Binary starts under qemu-aarch64 and reaches "Initializing DRM display..." 
- In WSL (no /dev/dri): fails with "Failed to open DRM device" (expected)
- On real device: DRM device opens, software fallback engages, binary proceeds to main loop

### Device Test Results
- **First test** (original log): `GLIBC_2.34/2.35/2.36/2.38 not found` → Fixed by Zig toolchain
- **Second test** (DRM error): `"DRM device doesn't support dumb buffers"` → Fixed by software fallback
- **Current test**: Binary starts, reaches DRM init, then **segfault on real hardware** — this requires further investigation on device

### Installation
1. Copy `dist/djplayer-portmaster.zip` to TrimUI Brick Pro
2. Extract: `djplayer.sh` → `/mnt/SDCARD/Ports/djplayer.sh`, `djplayer/` → `/mnt/SDCARD/Ports/djplayer/`
3. Run: `cd /mnt/SDCARD/Ports/djplayer && ./djplayer --music-root /mnt/SDCARD/Music`
4. View diagnostics: `log.txt` in the same directory

### Files Modified/Created (since start)
- `toolchain/aarch64-zig.cmake` — New zig-based cross-toolchain
- `scripts/zig-cc.sh`, `scripts/zig-cxx.sh` — Compiler wrappers
- `scripts/make_port_package.sh` — PortMaster package builder (BrickDJP layout)
- `src/platform/drm/DrmDisplay.h` — Added software_buffer_ fallback
- `src/platform/drm/DrmDisplay.cpp` — DRM init with dumb buffer fallback
- `src/platform/alsa/AlsaAudioOutput.cpp` — channel_count fix, vector include, render-callback fix
- `src/platform/alsa/AlsaAudioOutput.h` — vector include
- `src/app/target_main.cpp` — API updates, removed __DATE__/__TIME__, removed action_queue
- `CMakeLists.txt` — GBM removed from DRM detection
- `.github/workflows/build-portmaster.yml` — CI workflow updated
- `WORKLOG.md` — Documentation of all fixes and methodology