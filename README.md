# BrickDJP

A high-contrast, controller-first DJ deck for Trimui Brick Pro and Knulli.
The first playable milestone focuses on the Phase 1 deck UI, transport,
tempo nudging, cue points, and folder browsing.

## Screenshots (1024x768)

The images below are captured from the current UI with a simulated track.

| Playing | BPM unset ("----") |
|---|---|
| ![Playing](docs/images/ui-playing.png) | ![BPM unset](docs/images/ui-bpm-unset.png) |

| Browser |
|---|
| ![Browser](docs/images/ui-browser.png) |

### Themes

Choose from 12 themes with Function + Start (next) or Function + Select
(previous). Hot Cue colors remain fixed across themes.

| CLASSIC CDJ | FUTURE NEON | THE MATRIX HAS YOU... |
|---|---|---|
| ![CLASSIC CDJ theme](docs/images/ui-theme-01.png) | ![FUTURE NEON theme](docs/images/ui-theme-02.png) | ![THE MATRIX HAS YOU theme](docs/images/ui-theme-03.png) |
| ICE ICE BABY | SUNSET BOULEVARD | VAMPIRE AFTER DARK |
| ![ICE ICE BABY theme](docs/images/ui-theme-04.png) | ![SUNSET BOULEVARD theme](docs/images/ui-theme-05.png) | ![VAMPIRE AFTER DARK theme](docs/images/ui-theme-06.png) |
| HOT DOG STAND | BLUE MONDAY | GRAPE ESCAPE |
| ![HOT DOG STAND theme](docs/images/ui-theme-07.png) | ![BLUE MONDAY theme](docs/images/ui-theme-08.png) | ![GRAPE ESCAPE theme](docs/images/ui-theme-09.png) |
| TOXIC WASTE DISPOSAL | MINT CONDITION | MONO LISA |
| ![TOXIC WASTE DISPOSAL theme](docs/images/ui-theme-10.png) | ![MINT CONDITION theme](docs/images/ui-theme-11.png) | ![MONO LISA theme](docs/images/ui-theme-12.png) |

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

- Browse folders and load WAV, AIFF, MP3, FLAC, M4A, and AAC files from the selected music directory.
- M3U/M3U8 playlists: browse, create, add tracks, remove tracks, and reorder
  them on the device. Playlists are stored as UTF-8 `.m3u8` files with
  relative paths under `music/playlists/`; playlist files in music folders can
  also be opened directly.
- A Settings page (Function + Start) holds Playlists, Club Sound Tuner,
  Key Map, Theme, Tempo Range, Quantize, Master Tempo, help, about,
  DAC Keep Alive, and a
  hold-to-quit action, keeping the deck screen focused on performance.
- Key Map (Settings > Key Map): remap deck actions to controller buttons,
  Function/L2 chords, triggers, or right-stick directions. Conflicting
  assignments swap, so no action is left unbound; one binding or all
  bindings can be reset to defaults. Browser/Settings/Tuner navigation
  stays fixed, and the map persists in `keymap.txt`.
- DAC Keep Alive (Settings, off by default): mixes a constant noise floor
  (LOW about -89 dBFS RMS, HIGH about -76 dBFS RMS) into the output so USB
  DACs that auto-mute on digital silence do not cut the first 0.5-1 s of
  every track. Try LOW first at club PA gain.
- Club Sound Tuner (Function + A): a resident 5-band parametric EQ
  (FLAT / CLUB MILD / DONSHARI / USER presets, bypass, output gain, soft
  limiter) with pink/white noise, sine sweep, and spot-sine reference
  signals. Test signals start only while the track is stopped, are level
  capped, and auto-stop after 60 seconds.
- WAV decoding uses the vendored, pinned dr_wav revision in `third_party/dr_libs`.
- MP3 and FLAC use the pinned dr_mp3 and dr_flac decoders from `third_party/dr_libs`.
- Decode runs on a worker thread and feeds a 30-second, preallocated audio ring buffer.
- Performance log: every 5 s the decode thread appends one PERF line
  (decode CPU, render cost per audio second, ring fill minimum,
  warm-cache time, underruns) to `perf.log` next to the session file.
  `BRICKDJP_PERF_LOG` overrides the path; `off` disables the file.
  See `audio-quality-roadmap.md` Phase 0.
- Cue, hot-cue, and loop targets use predecoded warm regions, including tempo-stretched regions.
- SDL2_ttf renders UTF-8 titles with the bundled Noto Sans JP font in `assets/fonts`.
- Play/pause, cue preview, cue-point setting, and eight hot-cue slots.
- Band-limited sinc varispeed (64-tap windowed sinc, anti-aliased when
  pitching up) and Signalsmith Stretch spectral Master Tempo with 2 dB of
  stretch headroom, TPDF-dithered 16-bit output, and tempo ranges,
  held pitch bend, and live effective-BPM display.
- Tap-tempo, manual BPM correction, and beat/loop markers.
- Club-oriented overview/detail waveforms and beat-grid visualization.
- SDL2 audio output at 48 kHz stereo.

This is an early playable foundation, not yet the complete specification:
persistent library analysis, automatic BPM detection, and the remaining CDJ
controls are follow-up milestones. BPM is set by tapping (see Controls); there is no
automatic detection yet. PCM
memory is bounded by the 30-second read-ahead ring; waveform analysis is updated
incrementally as audio is decoded.

## Recovery and testing

Track loads are transactional: the new decoder is opened and test-decoded first,
and only then are the title, waveform, audio and metadata swapped together. A
failed load leaves the current deck (title, waveform, playback) untouched, shows
a reason code such as `M4A: NO MOOV` or `M4A: UNSUPPORTED CODEC` for 3 seconds
and writes it to the `LOAD:` lines of `log.txt`. Recoverable decoder read
failures are replaced with silence; unrecoverable source failures drain buffered
audio and fade out. Session state is atomically saved once per second under
`$XDG_STATE_HOME/brickdjp/session.state` (or `$HOME/.local/state/brickdjp/`) and
restored on startup.

Hot Cues A-H and loop settings are saved per track; older v1 session data is
migrated when no cue cache exists. If saving fails, `SAVE FAILED - SD CARD
ERROR` remains visible and pending track edits are retried every five seconds
and once on exit. Pending edits are held in memory and are lost if the final
retry also fails.

The Linux launcher retries a crashed process at most three times:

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
| T | Tap tempo (sets BPM) |
| O / H | Double / halve BPM |
| - / = | Adjust BPM by 0.01 (Shift: 0.1) |
| , / . | Beat-grid phase -1 / +1 ms (Shift: 10 ms) |
| Delete (hold 1 s) | Clear BPM |
| Tab | Browse / player |
| F2 | Settings |
| P in browser | Files / Playlists |
| X in browser | Add track / create playlist / remove playlist track |
| Y in playlist | Move track mode |
| Up / Down in browser | Select track |
| Enter | Open folder |
| L | Load selected WAV / AIFF / MP3 / FLAC / M4A / AAC |
| Left / Right | Beat jump |
| [ / ] / Backspace | Set loop in / out / exit loop |
| Escape | Quit |

SDL game-controller input is also enabled. The following table is generated from
`src/input/input_map.h` by `brickdjp_input_map_doc --write README.md`.

The browser scans folders on a worker thread. Only populated index tabs are
shown, spread across the available width. L2/R2 jump to the first item of
the previous/next populated tab, without wrapping; L1/R1 move one page.
Folders remain before tracks. Folder selections and scroll positions are saved
by name and restored after restart. Long selected names scroll; other names are
clipped on the right. Select switches between Files and Playlists. In Files, X
adds the selected track to a chosen playlist (or a new one). In a playlist, X
removes the selected track and Y toggles move mode for reordering with Up/Down.
Missing playlist tracks stay listed and are marked MISSING. Playlist edits are
saved immediately by atomic replacement.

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
| Function + Y | BPM /2 | - |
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

Hot Cue A-D use fixed colors (red / orange / yellow / green) and stay on the
waveform. L2 + face stores an empty slot at the current position (quantized to
the nearest beat when BPM and Quantize are on) or jumps to a stored slot;
Function + L2 + face deletes it. R2 alone cycles the loop: IN, OUT/start, EXIT, RELOOP. Manual
IN/OUT looping works without BPM; ×2 / ÷2 and Beat Loop require BPM and otherwise
show "SET BPM". Hot Cues and the loop range are saved per track under
`conf/cue-cache/` (tmp → rename; corrupt or wrong-version files read as unset).
Loop and jump edges use a 2 ms sample-accurate micro-fade in both Master Tempo
modes, and the loop/IN/OUT regions stay in the warm cache for instant triggering.

BPM is not auto-detected. A track without a stored BPM shows "----" and the
BPM-dependent features (beat-grid ticks, Quantize, Beat Jump) are disabled; using
them shows "SET BPM" for 1 s. Tempo % still works. Tap X (or T on the keyboard):
the second tap gives a provisional BPM, four or more taps confirm it. The BPM is
the median of the last 8 intervals (40-250 BPM only; a pause of 2 s or more
restarts). Taps use SDL event timestamps. While playing, the tapped BPM is
divided by (1 + tempo%/100) and the grid phase comes from the tap positions
(output latency constant `kOutputLatencyMs` in `src/core/BpmGrid.h`, default 0).
While stopped, only the BPM is set and the phase is the Cue point (or track
start). BPM and phase are stored per track in `conf/bpm-cache/` (tmp → rename);
a corrupt or wrong-version file is treated as unset. Keyboard: T tap, O / H
x2 / ÷2, - / = ±0.01 (Shift ±0.1), , / . phase ∓1 ms (Shift ∓10 ms), Delete
(hold 1 s) clear.

The detail (zoomed) waveform has 300 points/s with real low/mid/high bands. It
is analysed in the background after loading and cached under
`conf/waveform-cache/` (cache version in the file header; stale caches are
rebuilt). Until it is ready the 920-point overview data is shown.

D-pad hold: one step on press; repeat starts after 400 ms (10/s); from 1.2 s
30/s with 5x steps (browser: 1 row, 5 rows, then page). Tempo stops at 0.00%
for 300 ms. The A/B mapping, tempo direction and Function button are single
constants in `src/input/InputRepeat.h` (`kSwapAB`, `kDpadUpRaisesTempo`) and
`src/input/Input.cpp` (`kFunctionButton`).
Function + Start opens Settings; Quit there requires holding A for one second
and saves session, cues, browser position, theme, and tempo range before exit.
Holding controller Start + Select for 1.5 seconds also quits.
