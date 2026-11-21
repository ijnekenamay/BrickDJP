# DJPlayer Technical Architecture

> 技術設計書 / Version 1.1 / 2026-11-20  
> 対象: TrimUI Brick Pro (Allwinner A133P / ARM64 / Linux / 1GB RAM)  
> 関連: `DJPLAYER_SPEC.md`, `DJPLAYER_UIUX_POLICY.md`

## 1. 目的と決定事項

この文書は、機能仕様を実装可能な構造へ落とし込み、依存ライブラリ・スレッド間通信・音声処理・メモリ・ビルド・テスト・ライセンスの判断を一元管理する。

| 項目 | 方針 | 状態 |
|---|---|---|
| 言語 | C++17 | 推奨採用。変更は ADR 必須 |
| Build | CMake | 推奨採用 |
| UI / Input | SDL2 | 推奨採用。実機 backend を Phase 0 で検証 |
| Audio backend | USB-DAC + ALSA 実機 / SDL Audio host | `IAudioOutput` 越し。48kHz / 24bit を第一候補に実機測定で確定 |
| Codec | FFmpeg (libavformat/libavcodec/libswresample) | 最小構成でビルドし、license audit 後に確定 |
| Tags | TagLib | LGPL 条件を確認して採用 |
| Time stretch | SoundTouch を第一候補、Rubber Band 等と比較 | ベンチマーク前は未確定 |
| FFT | KissFFT | 推奨採用 |
| Database | SQLite | Phase 4 |
| Font | FreeType + FontManager | 推奨採用 |
| Unit test | GoogleTest または Catch2 | 片方のみ。Phase 0 で選択 |

「推奨採用」は技術的な第一候補を意味し、配布ライセンス監査と実機性能試験を通過するまでは「採用済み」と扱わない。

## 2. アーキテクチャ原則

1. **Core は OS / SDL / ALSA / FFmpeg に依存しない。** 外部ライブラリは adapter に閉じ込める。
2. **Audio callback は deadline-driven。** allocation、mutex、file I/O、logging、blocking call、例外送出を禁止。
3. **UI は音声処理を所有しない。** UI が停止/再描画遅延しても Audio Engine は再生を継続。
4. **Decoder と Analysis は worker thread。** Audio callback は PCM ring buffer を読むだけ。
5. **全曲 PCM 常駐を禁止。** 固定容量リングバッファと seek 再デコードを使う。
6. **依存は固定する。** version/commit/hash/license/build options を manifest に記録。
7. **交換可能性は interface で担保。** 特に AudioOutput、Decoder、TimeStretcher、FontManager。

## 3. レイヤー構造

```text
Application
  ├── UI (SDL2)
  ├── Input Mapping (SDL2 / evdev adapter)
  └── Use Cases
        └── Domain / Deck Controller (pure C++17)
              ├── DeckState / Cue / Loop / HotCue / BeatGrid
              └── Audio Engine (pure C++17)
                    ├── PCM Ring Buffer
                    ├── Resampler
                    ├── TimeStretcher interface
                    ├── Gain / Safety Limiter
                    └── IAudioOutput interface

Platform Adapters
  ├── ALSAAudioOutput / SDLAudioOutput
  ├── EvdevInputBackend (preferred for dedicated low-latency Linux input thread)
  ├── SDLInputBackend (host simulator / fallback where thread model permits)
  ├── LocalFileSystem
  └── Power / Display / Storage services

Workers
  ├── Decoder (FFmpeg adapter)
  ├── Tag Reader (TagLib adapter)
  └── Analysis (KissFFT + project algorithms)
```

### 3.1 推奨ディレクトリ

```text
djplayer/
├── CMakeLists.txt
├── cmake/                 # toolchain, dependency helpers
├── config/                # defaults.json, tokens.json, input-map.json
├── docs/                  # SPEC, UIUX, TECHNICAL_ARCHITECTURE, ADR
├── src/
│   ├── app/
│   ├── domain/             # deck state, cue/loop/tempo rules
│   ├── audio/              # engine, ringbuffer, resampler, stretcher API
│   ├── codec/              # decoder interfaces + FFmpeg adapter
│   ├── analysis/           # BPM, beat grid, key, waveform
│   ├── library/            # filesystem, tags, SQLite (Phase 4)
│   ├── ui/                 # SDL2 screens/widgets
│   ├── input/              # mapping/layers
│   └── platform/           # ALSA, SDL, power, storage adapters
├── tests/
├── tools/                  # analyze-cli, wav-gen, input-replay
└── third_party/            # pinned dependencies or documented system deps
```

## 4. Audio real-time design

### 4.1 Thread ownership

| Thread | Responsibility | Priority |
|---|---|---|
| Audio callback | Consume commands, read PCM ring, resample/stretch/mix/output, publish compact state | RT/highest available |
| Decoder worker | File read, codec decode, resample to engine format, fill ring | Normal; boost only when buffer low |
| UI/Main | SDL event pump, rendering, user commands | Normal |
| Input | Dedicated input acquisition for PLAY/PAUSE/CUE/HOT CUE; dispatch timestamped commands independently of UI rendering | Normal/high; not RT audio |
| Analysis | BPM/key/waveform/metadata | Low; throttle during playback |
| Logger | Flush bounded log queue to disk | Low |

### 4.2 Command queue rules

- Use one SPSC queue per producer (e.g. UI→Audio, emergency-input→Audio). Audio callback is the sole consumer.
- Never allow two producers to write the same SPSC queue. If producer count becomes dynamic, evaluate a bounded MPSC queue separately and benchmark it.
- Commands must be small, trivially copyable value types. No `std::string`, owning pointer, or heap allocation in queue payloads; use IDs/handles and preallocated command storage.
- Queue overflow policy must be explicit: coalesce continuous controls (jog/tempo), preserve edge-triggered commands (PLAY/CUE), count drops, and expose diagnostics.
- Define command priority: transport safety commands > cue/loop commands > continuous parameter updates > cosmetic/UI requests.

### 4.3 State publication

Do not implement a seqlock by concurrently reading/writing an ordinary non-atomic C++ struct. That is a data race and undefined behavior even if a sequence counter appears to detect torn reads.

Preferred implementation: bounded triple buffer with explicit ownership transfer, or immutable snapshots published through a proven atomic pointer/slot protocol. Keep the published state small and trivially copyable. Unit tests must stress writer/reader concurrency; use ThreadSanitizer on host builds where possible.

### 4.4 Callback restrictions

Forbidden inside callback:

- `new/delete`, `malloc/free`, vector/string growth
- mutex/condition variable/semaphore waits
- file/network I/O, codec calls that may allocate or block
- console/file logging, formatting, exceptions
- destruction of objects whose destructors may free memory

Allowed: bounded arithmetic, preallocated buffers, lock-free queue pop, ring-buffer reads, atomic operations with documented memory ordering. Callback duration and worst-case execution time must be measured, not inferred from average CPU use.

### 4.5 PLAY/CUE latency budget and verification

The two-player operating model depends on manual beatmatching. Transport controls must therefore be independent of the UI frame loop.

- Input acquisition runs on a dedicated Input thread. On Linux, prefer a direct `evdev` adapter for the critical transport controls so acquisition does not depend on SDL's main-thread event pump. SDL input may be used for the host simulator or as a measured fallback, but must not silently reintroduce UI-frame dependence. It timestamps PLAY/PAUSE/CUE/HOT CUE and sends edge-triggered commands through its own SPSC queue. The Audio callback consumes these commands at its next processing opportunity.
- PLAY/CUE must never initiate file I/O, codec decode, allocation, or decoder startup. `READY` means the required PCM is already present in the ring buffer.
- Proposed physical-button-to-analog-output targets: **10ms design target, 15ms normal acceptance, 20ms hard upper limit**. These are project targets, not assumed hardware guarantees; finalize them only after measuring the actual Brick Pro + USB-DAC path.
- Measure mean, P95, maximum and jitter/distribution over 100–1000 repetitions per control and per device. Repeat under normal load and stress (UI redraw, analysis, SD activity, CPU load).
- Compare 128 / 256 / 512 sample periods at 48kHz: 2.67 / 5.33 / 10.67ms per period respectively. A period duration is not end-to-end latency; input polling, ALSA buffer/period count, USB scheduling and DAC internal latency also contribute. Choose the smallest setting that meets latency targets with **zero XRUNs** under the acceptance workload. 1024 samples is not a normal candidate for this low-latency product goal.
- PLAY start fade: approximately 2ms, applied sample-by-sample in the Audio Engine without waiting for an additional period. PAUSE fade: 2–5ms. Listen and inspect transients (especially kick attacks) to ensure click prevention does not soften the beat unnecessarily.


## 5. Audio pipeline and memory

```text
File -> FFmpeg Decoder Worker -> Channel/Rate Conversion -> PCM Ring Buffer
                                                     -> Audio Callback
                                                        -> Tempo / Pitch stage
                                                        -> Gain / safety stage
                                                        -> float32-to-24bit output conversion
                                                        -> USB-DAC via ALSA (target) / SDL Audio (host)
```

- **Internal PCM format: float32 stereo.** This is the common engine format for gain, EQ, time-stretch and safety processing. Decoder/resampler workers convert source formats before writing to the PCM ring.
- **Engine/output sample rate: 48kHz standard.** 44.1kHz sources are resampled to 48kHz in the decoder/resampler path, not in the PLAY command path. If the target DAC/ALSA stack cannot reliably run 48kHz, document and decide a fallback in an ADR.
- **External USB-DAC output: 24-bit integer stereo at 48kHz** as the target. Negotiate the exact ALSA format supported by the device: packed 24-bit (`S24_3LE`) or 24 valid bits in a 32-bit container (`S24_LE`), for example. Record valid bits separately from container size; never assume the enum name alone describes the DAC's effective resolution.
- The decoder worker performs codec operations and file reads. It must be able to seek and refill the ring after a jump.
- Ring capacity starts at 8–16 seconds per deck; exact size is measured against SD read latency and worst-case decoder throughput. At 48kHz float32 stereo this is about 3.1–6.1MB per deck.
- At 48kHz float32 stereo, the stream is 384,000 bytes/s; 30 minutes would be about 691.2MB. Never decode an entire track into RAM as the normal playback path.
- Waveform peak pyramid is generated in background and cached separately. It is not a substitute for audio PCM and should use compact min/max values.
- Track loading becomes playable when a minimum prebuffer is available; loading and analysis continue asynchronously.

## 6. Library decisions and selection gates

### 6.1 FFmpeg

Use `libavformat`, `libavcodec`, and `libswresample` behind `IAudioDecoder`. Enable only required demuxers/decoders. Verify MP3/WAV/FLAC first; AAC/ALAC are later phases. Record exact configure flags and resulting license classification. Do not assume “FFmpeg is LGPL” universally: GPL-enabled components/build flags can change obligations. If distribution terms are unclear, disable the relevant component or obtain legal review.

### 6.2 TagLib

Use TagLib for ID3v2, Vorbis comments, MP4 metadata and artwork metadata. Avoid writing a home-grown parser for multiple tag formats. Decode/normalize text outside RT threads and retain original path/metadata when malformed tags are encountered.

### 6.3 Time stretching

Create `ITimeStretcher` with `prepare`, `setTempoRatio`, `process`, `reset`, and latency reporting. Benchmark SoundTouch against at least one alternative (e.g. Rubber Band) on A53. Compare:

- tempo ratios at ±6%, ±16%, and extreme/WIDE range;
- transient smearing, kick/snare integrity, stereo image and phase;
- CPU worst-case, memory, algorithmic latency, startup delay;
- behavior during rapid jog/pitch changes and enable/disable transitions.

Do not choose on license or CPU alone. The chosen quality preset and license must be documented. If no implementation meets CPU/quality limits, defer Master Tempo rather than compromise basic playback stability.

### 6.4 FFT / analysis

KissFFT is the transform primitive, not the complete BPM solution. Keep onset detection, tempo candidate scoring, half/double-time resolution, downbeat selection, confidence, manual grid correction and cache format as project-owned algorithms. Maintain a versioned evaluation corpus and regression metrics.

### 6.5 Fonts

Use FreeType through a project `FontManager`. Responsibilities: font fallback chain, CJK glyph coverage, glyph cache, tabular digits, consistent baseline/metrics and fallback diagnostics. SDL_ttf may be used as a wrapper where it does not prevent these requirements. Bundle a tested font subset and preserve license notices.

## 7. Audio output abstraction

```cpp
class IAudioOutput {
public:
    virtual ~IAudioOutput() = default;
    virtual Result<void> open(const AudioConfig&) = 0;
    virtual void start() = 0;
    virtual void stop() noexcept = 0;
    virtual AudioDeviceInfo info() const = 0;
};
```

The actual callback should be a C-style/noexcept entry point owned by the backend and call a preallocated `AudioEngine::render()` method. The interface above is conceptual; avoid virtual dispatch chains or allocations in the inner sample loop.

- Hardware: target an external USB Audio Class DAC and implement ALSA direct first if the OS exposes a usable PCM device and permissions. Verify USB host power/compatibility, device enumeration, channel count, supported rates/formats, period/buffer size, XRUN recovery and device reopen.
- Target stream format: 48kHz / 24 valid bits / stereo. Accept the exact packed/container format advertised by ALSA and record it in diagnostics. If only 16-bit output is available, treat this as a hardware compatibility limitation and make it visible; do not silently describe it as 24-bit.
- Host: SDL Audio backend for development and automated smoke tests.
- Compare both on the actual target OS. SDL Audio may itself use ALSA underneath; the comparison is about control, latency, format conversion and recovery behavior, not simply API names.
- Calibrate analog output level for each DAC/device pair. OUTPUT ATT. must be applied in app DSP after the OS volume path is understood. Do not claim hardware volume bypass until tested on the target OS.

## 8. Build, quality and CI

### 8.1 Compiler baseline

- C++17; GCC/Clang supported. Use the target toolchain version recorded in CI.
- Warnings: `-Wall -Wextra -Wpedantic`; treat project warnings as errors after baseline cleanup.
- Use `clang-format` and `clang-tidy`; keep project-specific checks documented.
- Sanitizers on host: ASan + UBSan; TSan for queue/state concurrency tests where supported.

### 8.2 CMake

- Separate `djplayer_core`, `djplayer_platform`, `djplayer_ui`, and executable targets.
- Dependency versions are pinned. Prefer reproducible vendored/submodule/source archive with checksum, or a pinned package lock; never fetch a floating branch at build time.
- Cross-compilation toolchain file for aarch64. Keep host and target build options explicit.
- Feature flags for optional codecs/backends; print a build summary showing enabled components.

### 8.3 CI pipeline

Every PR:

1. Host configure/build.
2. aarch64 configure/build (cross compile).
3. Unit tests for domain/audio/analysis.
4. ASan/UBSan tests; TSan concurrency suite where available.
5. clang-format check and clang-tidy.
6. BPM evaluation corpus regression.
7. License manifest / third-party notice validation.

Hardware-only tests (USB-DAC/ALSA format negotiation, button-to-output latency, XRUNs, real controller, display, battery, thermals) are tracked as a Phase 0/acceptance checklist and must attach measurement logs to the release candidate.

## 9. Logging and diagnostics

- Audio callback writes compact counters/events to a bounded lock-free diagnostic buffer; a low-priority logger drains it.
- Track underrun count, max callback duration, callback deadline misses, PCM fill level, decoder starvation, seek refill time, output sample rate, negotiated ALSA sample format/valid bits, output device identity, backend errors and temperature when available.
- Provide a diagnostic measurement mode for input-event timestamp → Audio command consumption → DAC loopback/analog output latency. Record mean/P95/max/jitter per control.
- Never format strings or write files in RT callback.
- Diagnostics should be available in a hidden debug screen and a text log export for bug reports.

## 10. Settings and user data

- `config/defaults.json` is the single source of factory defaults, including OUTPUT ATT. default −6 dB.
- User settings have `schema_version`; migrations are deterministic and tested.
- Track data (Cue/Hot Cue/Grid/Loop) is separate from global settings and cache data.
- Save through temp file + flush + atomic rename. Preserve previous file until the new file validates.
- Cache is disposable; user data is not. Corrupt cache may be deleted/rebuilt, corrupt user data must be backed up before recovery.

## 11. Licensing and dependency governance

`third_party/manifest.md` must record for each dependency:

- project name, exact version/commit and source URL;
- license identifier and included license/notice file;
- build flags and enabled modules/codecs;
- static/dynamic linking choice and distribution implications;
- local patches and update date.

Before public distribution, review the complete linked dependency graph, especially FFmpeg and time-stretch libraries. This document is engineering guidance, not legal advice.

## 12. Architecture Decision Records

Create `docs/decisions/ADR-NNN-title.md` for decisions that affect architecture, dependency, file formats, audio behavior or compatibility. Each ADR includes context, options, decision, consequences, status, date and test evidence. Revisit only when new evidence justifies it.

Initial ADR candidates:

- ADR-001: SDL2 renderer/backend selection on Brick Pro.
- ADR-002: ALSA direct vs SDL Audio for hardware output.
- ADR-003: FFmpeg build configuration and codec scope.
- ADR-004: SoundTouch vs alternative time-stretch engine.
- ADR-005: PCM ring-buffer capacity and engine sample format.
- ADR-006: Font stack and bundled font licenses.

## 13. Phase 0 exit criteria

Phase 0 is complete only when all are true:

- host and aarch64 builds are reproducible;
- actual OS, screen mode, controller mapping and audio device are documented in `docs/hw-notes.md`;
- ALSA/SDL backend measurements include XRUNs, callback duration, latency and recovery;
- 30-minute continuous sine/music playback on hardware has zero XRUNs in the acceptance configuration;
- queue/snapshot/ring-buffer stress tests pass; no TSan-reported data race in host concurrency tests;
- CJK font rendering and physical readability are checked on device;
- dependency versions and license notices are complete;
- settings defaults are centralized and schema migration tests pass.
