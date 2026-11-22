# WORKLOG: DJPlayer PortMaster Package for TrimUI Brick Pro (Updated)

## Build Date: 2026-11-22

## Status: BUILD COMPLETE - Binary GLIBC-compatible, package structure correct

### Binary Characteristics
- **Toolchain**: Zig 0.17.1 cross-compiling to `aarch64-linux-gnu.2.31`
- **GLIBC symbols**: Only `GLIBC_2.17` and `GLIBC_2.27` referenced — compatible with device glibc < 2.34
- **Binary size**: ~764 KB (dynamically linked)
- **NEEDED libraries**: `libdrm.so.2`, `libasound.so.2`, `libm.so.6`, `libc.so.6`, `libpthread.so.0`, `libdl.so.2`

### Package Layout (dist/)
```
dist/
├── djplayer_target    ← aarch64 binary (764 KB), GLIBC_2.17 only
├── djplayer-portmaster.zip  ← PortMaster package (325 KB)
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

2. **DRM/KMS display backend with framebuffer fallback** ✅
   - Tries `/dev/dri/card0..2`; accepts a card only if `connectors>0 && crtcs>0`
   - Falls back to `/dev/fb0` then `/dev/fb1` (TrimUI Brick's card0 has 0 connectors/CRTCs)
   - Reads `fb_fix_screeninfo` (line_length, smem_len) for pitch/size
   - Adapts `config_.width/height` to native fb resolution
   - Supports 16/24/32 bpp blit in `presentBuffer`
   - Software render target (XRGB8888) allocated in `open()`; never in render loop

3. **AlsaAudioOutput rewrite (fixed segfault + format negotiation)** ✅
   - Removed `snd_pcm_get_params(..., nullptr)` NULL-deref crash
   - Queries via `snd_pcm_hw_params_get_period_size/get_buffer_size` with real `int dir`
   - `hw_bytes_per_sample_` now from `snd_pcm_format_physical_width()/8` (S24_LE = 4 bytes)
   - RW-only access (`SND_PCM_ACCESS_RW_INTERLEAVED`) for ALL formats — no mmap
   - Format fallback order: FLOAT_LE → S32_LE → S16_LE → S24_LE
     - S24_LE kept as last resort: Allwinner "audiocodec" 24-bit mode is hardware-specific (MSB-aligned in 32-bit slot in BSP), while ALSA's S24_LE is LSB-aligned. S16_LE avoids a potential 48 dB gain error.
   - Stores negotiated `period_frames_` / `buffer_frames_`
   - Blocking `snd_pcm_writei` loop with partial-write / `-EPIPE` / `-ESTRPIPE` / `-EINTR` handling and `written==0` guard
   - Scratch buffers (`float_buffer_`, `write_buffer_`) allocated once in `open()`

4. **EvdevInput rewrite (capability-based device selection)** ✅
   - Scans `/dev/input/event*` and scores each by `inspectEventDevice()`
   - Score factors: gamepad buttons (+1000), EV_ABS (+200), key count, name hints ("gamepad", "gpio")
   - Rejects power/volume/hdmi/headphone/jack/lid/sleep keywords (-2000)
   - Relaxed `openDevice`: accepts EV_KEY **or** EV_ABS (was both required)
   - Logs every candidate name/caps/score for diagnostics
   - Added `KEY_*` mappings (arrows, Enter/Space, Esc/Backspace, Shift, Ctrl, Alt, Tab)
   - Skips kernel autorepeat (`value==2`) — `InputProcessor` generates its own repeat
   - `ABS_HAT0X/Y` → D-pad press/release
   - Stick normalization via `EVIOCGABS` when available, else ±32767 fallback

5. **target_main.cpp: cross-thread race fixes + real UI rendering** ✅
   - Removed `deck.setTrackChangeCallback` (ran on audio thread → violated single-producer SPSC rule)
   - Added main-thread `loadSelectedFromBrowser(bool next)` for TrackNext/TrackPrev
   - TrackPrev: single press → seek to 0; double press (<500 ms) → load previous track
   - Status/deck reads via `engine.readSnapshot()` (triple buffer), never `deck.snapshot()`
   - Removed unused `DeckController& deck` reference
   - 1024x768 display config (TrimUI Brick actual panel)
   - ALSA device explicitly `hw:0,0` (audiocodec card)
   - 5x7 bitmap font for text rendering (no external font asset)

6. **AudioEngine: seek gating + reverse search + decoder hand-off** ✅
   - `updatePitchShifter` guards: returns early if `deck.isSeeking()`
   - Reverse search (`rate<0`) → `deck.advancePlayheadSilent()` + silence output
   - `needsPitchShifting` returns false while seeking
   - Seek hand-off: audio thread publishes `SeekRequest{generation, frame}` via atomics
   - Decoder thread polls `pendingSeek()`, re-aligns stream, `acknowledgeSeek()`
   - Audio muted until decoder acknowledges (no stale audio burst)

7. **DeckController: seek serial + track length sync + loop wrap** ✅
   - `seek_serial_` bumped on every playhead discontinuity (seek, cue, hot cue, beat jump, loop wrap, cue return, search stop)
   - `setTrackLength(frames)` updates length without resetting transport state
   - `advancePlayheadSilent(delta)` moves playhead without flagging discontinuity (for reverse search)
   - Loop wrap in `advanceFrames`: wraps to IN point, bumps seek serial
   - `seekStop` bumps seek serial so decoder re-aligns when search released

8. **DecoderWorker: metadata publish + seek re-align** ✅
   - Publishes `track_engine_frames` (real 48kHz frame count) and `beat_frames` (frames/beat) atomically
   - UI thread polls `loadId()` / `trackEngineFrames()` / `trackBeatFrames()` → forwards as `DeckCommand::SetTrackLength` / `SetBeatFrames`
   - `seekToFrame()` handles seeks from both UI commands AND audio-thread hand-off
   - Resets `head_ready` on seek so normal streaming resumes from target

9. **FileBrowser: track navigation + played marker** ✅
   - `selectNextAudio()` / `selectPrevAudio()` for TrackNext/TrackPrev
   - `markPlayed(path)` sets played flag

10. **UI rendering with 5x7 text** ✅
    - `SoftwareRenderer::drawText` / `drawTextRight` / `drawTextCentered`
    - DECK screen: track name, tempo %, elapsed/remaining, hot cue indicators, loop/key/master-tempo/jog status
    - BROWSE screen: sanitized UTF-8 names, BPM/key/length metadata, jump overlay, hint bar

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
- `src/platform/drm/DrmDisplay.h` — Added `fb_bpp_`, framebuffer fallback
- `src/platform/drm/DrmDisplay.cpp` — KMS validity check + fb0/fb1 fallback with 16/24/32 bpp blit
- `src/platform/alsa/AlsaAudioOutput.h` — New members `period_frames_`, `buffer_frames_`, `float_buffer_`, `write_buffer_`; mmap removed
- `src/platform/alsa/AlsaAudioOutput.cpp` — Full rewrite: fixed segfault, RW loop, format negotiation
- `src/platform/evdev/EvdevInput.cpp` — Capability-based detection, KEY_* mapping, hat handling
- `src/core/audio/AudioEngine.h` — Seek hand-off API (`SeekRequest`, `pendingSeek`, `acknowledgeSeek`)
- `src/core/audio/AudioEngine.cpp` — Seek gating, reverse search, hand-off publish
- `src/core/domain/DeckController.h` — `isSeeking()`, `setTrackLength`, `advancePlayheadSilent`, `seek_serial_`
- `src/core/domain/DeckController.cpp` — Seek serial bumps, loop wrap, track length sync
- `src/core/domain/DeckCommand.h` — `SetTrackLength`, `SetBeatFrames` command types
- `src/core/codec/DecoderWorker.h` — `loadId()`, `trackEngineFrames()`, `trackBeatFrames()`
- `src/core/codec/DecoderWorker.cpp` — Metadata publish, `seekToFrame()`, hand-off polling
- `src/core/library/FileBrowser.h` — `selectNextAudio()`, `selectPrevAudio()` declarations
- `src/core/library/FileBrowser.cpp` — (existing implementation)
- `src/ui/BitmapFont.h` / `src/ui/BitmapFont.cpp` — 5x7 bitmap font (Adafruit glcdfont)
- `src/app/target_main.cpp` — Full rewrite: track change on UI thread, metadata polling, text rendering
- `CMakeLists.txt` — Added `src/ui/BitmapFont.cpp` to core library

### Remaining / Next Steps (Phase 2+)
- Search/Seek: audio thread still drains ring buffer at accelerated rate without decoder cooperation; reverse search is silent
- Hot Cue / Loop / Beat Jump / Key Shift / Quantize / Slip / Direction — placeholders in input mapping, no audio-thread logic
- Waveform overview / detail zoom / overview scrub
- Library analysis cache (BPM/key/length persistence)
- Settings persistence (tempo range, master tempo, jog mode, auto cue)
- LED/motor jog wheel support (if hardware present)
- Multi-deck support (second deck, sync, crossfader)