# BrickDJP

A high-contrast, controller-first single-deck DJ player for Trimui Brick Pro
and Knulli (1024x768, 48 kHz stereo). Early release, in active
development: readable at a glance, instant hot cues, and clean
pitch/tempo processing. Aiming for professional use, not there yet.

![Playing](docs/images/ui-playing.png)

## Install

Download `BrickDJP.zip` from the latest release and extract it into the
PortMaster folder on your device. Put music files under `brickdjp/music/`.
Launch BrickDJP from PortMaster.

## Features

- Formats: WAV, AIFF, MP3, FLAC, M4A, AAC. Folder browser with index tabs
  (numbers, A-Z, kana rows) and M3U/M3U8 playlists (create, add, remove,
  reorder on device; stored under `music/playlists/`).
- Transport: play/pause, cue preview, 8 hot cues (A-H), manual and beat
  loops, beat jump, return to first beat. Hot cues, loops, BPM and waveform
  data are cached per track.
- Tempo: +/-6/10/16% and Wide ranges, pitch bend, tap tempo with onset
  snapping (no automatic BPM detection), quantize. Left stick: analog
  pitch bend (left/right, +/-8%) and CDJ-style tempo fader (up/down).
- Audio quality: band-limited sinc varispeed; Signalsmith Stretch spectral
  Master Tempo with transient layer, continuous tempo changes, optional
  multi-resolution band-split stretch (Settings, off by default), float
  sinc sample-rate conversion, TPDF-dithered output. See
  `docs/audio-quality-roadmap.md`.
- Club Sound Tuner (Function + A): resident 5-band parametric EQ with
  presets, bypass, gain, soft limiter, and level-capped reference signals
  (noise, sweep, spot sine) for tuning a club PA.
- DAC Keep Alive (Settings, off by default): a low noise floor so USB DACs
  that auto-mute on digital silence do not cut track heads. Try LOW first.
- Settings page (Function + Start): playlists, tuner, key map (remappable
  deck controls, persisted in `keymap.txt`), theme (12 themes), tempo
  range, quantize, Master Tempo, multi-res stretch, DAC Keep Alive, help,
  about, hold-to-quit.
- Reliability: transactional track loads, session restore, predecoded warm
  regions for instant cue/loop triggering, 30-second read-ahead ring, and a
  `perf.log` performance record (see `docs/device-test-checklist.md`).

## Build

Requires SDL2 development files and a C++17 compiler. On Ubuntu/WSL:

```sh
sudo apt install -y cmake ninja-build g++ pkg-config libsdl2-dev libsdl2-ttf-dev
cmake -S . -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```

For Knulli, build with an AArch64 cross-compiler and a firmware-matched
sysroot (SDL2/SDL2_ttf headers and libraries):

```sh
cmake -S . -B build-aarch64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/knulli-aarch64.cmake \
  -DKNULLI_SYSROOT=/path/to/knulli-sysroot \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-aarch64
```

Package the ARM binary with the PortMaster launcher (`BrickDJP.sh` +
`brickdjp/`) for device use. Logs land in `brickdjp/log.txt`; share it when
reporting a startup failure.

Third-party components and licenses: [`THIRD_PARTY_NOTICES`](THIRD_PARTY_NOTICES).
Japanese manual: [`マニュアル.md`](マニュアル.md).

## Controls

Keyboard: Space play/pause, C cue, Up/Down tempo (Shift fine), R range,
M Master Tempo, Q/E pitch bend, 1-4 / Shift+1-4 hot cues, T tap BPM,
O/H BPM x2 / /2, Tab browser, F2 settings, Escape quit.

Controller table below is generated from `src/input/input_map.h` by
`brickdjp_input_map_doc --write README.md`. Deck actions can be remapped in
Settings > Key Map; browser/settings navigation stays fixed.

<!-- input-map:start -->

| Controller (printed labels) | Deck | Browser |
|---|---|---|
| A | Play / pause | Open folder / load track |
| B | Cue / hold to preview | Parent folder / close |
| X | Tap BPM | Add / create / remove |
| Y | Toggle Quantize | Move playlist track |
| D-pad Up | Tempo + | Scroll up |
| D-pad Down | Tempo - | Scroll down |
| D-pad Left | Beat jump backward | - |
| D-pad Right | Beat jump forward | - |
| L1 | Pitch bend - | Previous page |
| R1 | Pitch bend + | Next page |
| L2 | - | Previous group |
| L2 + A | Hot Cue A / E | - |
| L2 + B | Hot Cue B / F | - |
| L2 + X | Hot Cue C / G | - |
| L2 + Y | Hot Cue D / H | - |
| R2 | Loop IN / OUT / EXIT / RELOOP (release) | Next group |
| Right stick Up | Loop length x2 | - |
| Right stick Down | Loop length /2 | - |
| Right stick Left | Select fewer beats | - |
| Right stick Right | Select more beats | - |
| R3 | Hot Cue page A-D / E-H | - |
| Select | Cycle tempo range | Files / Playlists |
| Start | Open browser | Close browser |
| Function + Up | Fine tempo +0.02% | - |
| Function + Down | Fine tempo -0.02% | - |
| Function + Left | Grid -1 ms (hold: -10 ms) | - |
| Function + Right | Grid +1 ms (hold: +10 ms) | - |
| Function + L1 | BPM -0.01 (hold: -0.1) | - |
| Function + R1 | BPM +0.01 (hold: +0.1) | - |
| Function + X | BPM x2 | - |
| Function + L2 | BPM /2 | - |
| Function + L2 + A | Delete Hot Cue A / E | - |
| Function + L2 + B | Delete Hot Cue B / F | - |
| Function + L2 + X | Delete Hot Cue C / G | - |
| Function + L2 + Y | Delete Hot Cue D / H | - |
| Function + B (hold 1 s) | Clear BPM | - |
| Function + A | Club Sound Tuner | Club Sound Tuner |
| Function + Start | Settings | Settings |
| Start + Select (hold 1.5 s) | Quit | Quit |
| Function + Select | Return to first beat | - |
| Function + Right stick Left | Key shift -1 semitone | - |
| Function + Right stick Right | Key shift +1 semitone | - |
| Function + R3 | Key shift reset | - |

<!-- input-map:end -->
