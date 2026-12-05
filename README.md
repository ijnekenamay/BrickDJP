# BrickDJP

A high-contrast, controller-first DJ deck for Trimui Brick Pro and Knulli.
The first playable milestone focuses on the Phase 1 deck UI, transport,
tempo nudging, cue points, and folder browsing.

## Build

Requires SDL2 development files and a C++17 compiler. On Ubuntu/WSL:

```sh
sudo apt update
sudo apt install -y cmake ninja-build g++ pkg-config libsdl2-dev libsdl2-ttf-dev
cmake -S . -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```

For Knulli, install an AArch64 cross-compiler and extract a firmware-matched
sysroot containing SDL2 and SDL2_ttf headers and libraries. Then build with:

```sh
cmake -S . -B build-aarch64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/knulli-aarch64.cmake \
  -DKNULLI_SYSROOT=/path/to/knulli-sysroot \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-aarch64
```

The display opens at 1024x768, with a resizable window for desktop testing.
Package the ARM binary with the appropriate PortMaster launcher for device use.

## First milestone

- Browse folders and load WAV, MP3, FLAC, M4A, and AAC files from the selected music directory.
- WAV decoding uses the vendored, pinned dr_wav revision in `third_party/dr_libs`.
- MP3 and FLAC use the pinned dr_mp3 and dr_flac decoders from `third_party/dr_libs`.
- Decode runs on a worker thread and feeds a 30-second, preallocated audio ring buffer.
- Cue, hot-cue, and loop targets use predecoded warm regions, including tempo-stretched regions.
- SDL2_ttf renders UTF-8 titles with the bundled Noto Sans JP font in `assets/fonts`.
- Play/pause, cue preview, cue-point setting, and eight hot-cue slots.
- Hermite-resampled varispeed and SoundTouch 2.4.1 Master Tempo, with tempo ranges,
  held pitch bend, and live effective-BPM display.
- Tap-tempo, manual BPM correction, and beat/loop markers.
- Club-oriented overview/detail waveforms and beat-grid visualization.
- SDL2 audio output at 48 kHz stereo.

This is an early playable foundation, not yet the complete specification:
persistent library analysis, automatic BPM detection, and the remaining CDJ
controls are follow-up milestones. BPM starts at a clearly
marked manual 124 BPM; automatic track analysis is not implemented yet. PCM
memory is bounded by the 30-second read-ahead ring; waveform analysis is updated
incrementally as audio is decoded.

## Recovery and testing

Failed track loads leave the current deck playing. Recoverable decoder read
failures are replaced with silence; unrecoverable source failures drain buffered
audio and fade out. Session state is atomically saved once per second under
`$XDG_STATE_HOME/brickdjp/session.state` (or `$HOME/.local/state/brickdjp/`) and
restored on startup. The Linux launcher retries a crashed process at most three
times:

```sh
sh scripts/run-brickdjp.sh
```

The PortMaster launcher records startup diagnostics and application output in
`brickdjp/log.txt`; the previous launch is kept as `brickdjp/log.txt.previous`.
If the package directory is missing, it writes `BrickDJP.log.txt` beside the
launcher instead. Share the log when reporting a startup failure.
For nonstandard installations, `BRICKDJP_CONTROL_DIR` can specify the directory
containing PortMaster's `control.txt`.
On the `mali` SDL video driver, BrickDJP tries the software renderer first to
avoid device-specific accelerated rendering failures. Set `SDL_RENDER_DRIVER`
to explicitly select a different SDL renderer for troubleshooting.

The headless endurance runner defaults to 10 minutes and accepts longer runs:

```sh
SDL_AUDIODRIVER=dummy build-host/brickdjp_audio_endurance --duration-seconds 3600
```

Sanitizers use separate CMake build directories:

```sh
cmake -S . -B build-asan -DBRICKDJP_ENABLE_ASAN_UBSAN=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
cmake -S . -B build-tsan -DBRICKDJP_ENABLE_TSAN=ON
cmake --build build-tsan
ctest --test-dir build-tsan --output-on-failure
```

Third-party component and license references are listed in
[`THIRD_PARTY_NOTICES`](THIRD_PARTY_NOTICES).

## Controls

| Keyboard | Action |
|---|---|
| Space | Play / pause |
| C (hold) | Cue preview; press while stopped away from cue to set cue |
| Up / Down | Tempo up (faster) / down; hold Shift for 0.02% fine adjustment; holding accelerates |
| R | Cycle tempo range: ±6%, ±10%, ±16%, Wide |
| M | Toggle Master Tempo |
| Q / E (hold) | Pitch bend down / up |
| 1-4 / Shift+1-4 | Hot Cue A-D / E-H |
| T | Tap tempo |
| O / H | Double / halve BPM |
| - / = | Adjust BPM by 0.1 |
| Tab | Browse / player |
| Up / Down in browser | Select track |
| Enter | Open folder |
| L | Load selected WAV / MP3 / FLAC / M4A / AAC |
| Left / Right | Beat jump |
| [ / ] / Backspace | Set loop in / out / exit loop |
| Escape | Quit |

SDL game-controller input is also enabled.

| Controller (printed labels) | Deck | Browser |
|---|---|---|
| A | Play / pause | Open folder / load track (returns to deck) |
| B (hold) | Cue | Parent folder / close |
| D-pad Up / Down | Tempo + / - (0.1%) | Scroll list |
| Function + D-pad Up / Down | Tempo 0.02% | - |
| D-pad Left / Right | Beat jump | - |
| L / R | Pitch bend | Scroll 10 rows |
| X / Y | Hot Cue page / Quantize | - |
| Start | Open browser | Close |
| Select (tap) | Cycle tempo range ±6 → ±10 → ±16 → WIDE (saved, restored at launch) | - |
| Function + Start / Function + Select | Next / previous UI theme (12 themes; name shown 1.5 s; saved) | Same |

The detail (zoomed) waveform has 300 points/s with real low/mid/high bands. It
is analysed in the background after loading and cached under
`conf/waveform-cache/` (cache version in the file header; stale caches are
rebuilt). Until it is ready the 920-point overview data is shown.

D-pad hold: one step on press; repeat starts after 400 ms (10/s); from 1.2 s
30/s with 5x steps (browser: 1 row, 5 rows, then page). Tempo stops at 0.00%
for 300 ms. The A/B mapping, tempo direction and Function button are single
constants in `src/input/InputRepeat.h` (`kSwapAB`, `kDpadUpRaisesTempo`) and
`src/input/Input.cpp` (`kFunctionButton`).
Hold controller Start + Select for 1.5 seconds to quit.
