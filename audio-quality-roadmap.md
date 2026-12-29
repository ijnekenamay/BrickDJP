# BrickDJP Audio Quality Roadmap

Goal: professional-club-usable Master Tempo and varispeed on Trimui Brick Pro
(Allwinner A133 Plus, quad Cortex-A53 up to 1.8 GHz, 1 GB RAM), without
sacrificing the responsiveness that makes the deck playable.

## Where we are (2026-12-30, v0.5.1)

Phase 0-6 implemented 2026-12-28; device verdicts still pending for
Phase 4 (multi-res A/B) and parts of Phase 2/3/6 feel. Key shift was
removed 2026-12-30. Open concerns: MT tempo-change reflection delay
(~1 s ring truncation) needs on-device measurement and shortening;
warm re-render after tempo moves should wait for tempo to settle.

## Where we were (2026-12-27, commit 76ef9f9)

- Master Tempo ON: Signalsmith Stretch, block 4096 / interval 1024,
  split computation, -2 dB pre-stretch headroom, +2 dB makeup with soft knee.
- Master Tempo OFF: 64-tap Blackman windowed-sinc varispeed,
  measured sine error -84 to -113 dB (was -15 to -47 dB with 4-point cubic).
- Final 16-bit conversion: TPDF dither, exact silence stays silent.
- Architecture advantages we already have:
  - Single deck, so the whole CPU budget serves one stream.
  - Decode thread renders ahead into a ~30 s ring buffer
    (1406 blocks x 1024 frames at 48 kHz), so stretch cost is smoothed
    over time instead of hitting the audio callback.
  - Warm cache pre-renders Hot Cue / loop neighbourhoods
    (11 targets, -1 s / +3 s windows).
- Known weak points:
  - Source conversion (e.g. 44.1 kHz -> 48 kHz) goes through SDL
    AudioStream with 16-bit intermediates; its resampling quality is
    uncontrolled and it quantizes before the stretcher.
  - Tempo changes restart the stretcher, so riding the fader or pitch
    bend with Master Tempo ON is not as smooth as on pro gear.
  - Single-resolution spectral processing: no explicit transient
    handling, so kick/clap attacks can smear at larger tempo offsets.
  - No on-device CPU measurement yet; host numbers do not prove
    Cortex-A53 headroom.

## CPU budget rules

- The audio callback must never run the stretcher. All heavy work stays
  on the decode thread, ahead of playback.
- Target: stretch + SRC + EQ together below ~35% of one Cortex-A53 core
  in steady state, leaving cores for UI, waveform, browser and warm
  cache rendering. Peaks are absorbed by the 30 s ring.
- Every phase ships with an on-device measurement (decode-thread busy
  ratio, ring fill minimum, underrun count) before it becomes default.
- Quality modes, if needed, degrade in this order: smaller stretch
  block -> fewer sinc taps -> bypass transient layer. Never degrade by
  dropping audio.

## Phase 0: Measure on real hardware

Status: instrumentation implemented 2026-12-27. The decode thread
writes one PERF line every 5 s to SDL_Log and to perf.log next to the
session file (BRICKDJP_PERF_LOG overrides the path, "off" disables the
file): mt, rate, src, cpu_wall_pct (share of one core), render_pct
(cost of one second of audio as a share of real time), audio_s,
ring_min/ring_now blocks, warm count/ms, underrun delta.
Baseline numbers from the Brick are still to be recorded below.

- Add lightweight instrumentation: decode-thread CPU time per rendered
  second, ring fill watermark, warm-cache render time, underruns.
  Surface in a debug overlay or log file, not the performance UI.
- Baseline matrix: MT ON at -16/-8/+8/+16%, MT OFF at +/-16%,
  FLAC 44.1 kHz and WAV 48 kHz, EQ on/off.
- Acceptance: numbers recorded in this file; later phases compare
  against them.

## Phase 1: Float pipeline and controlled sample-rate conversion

- Replace SDL AudioStream conversion with our own polyphase sinc SRC
  (reuse the RateResampler kernel design), float end to end:
  decode -> float -> SRC to 48 kHz -> stretch/varispeed -> EQ -> dither.
- Removes one 16-bit quantization and an unknown-quality resampler
  from the chain; 44.1 kHz club files benefit most.
- CPU: moderate, predictable; polyphase tables keep it cheap.
- Acceptance: 44.1 kHz sine sweep alias/image products below -90 dB;
  bit-exact passthrough retained for 48 kHz at rate 1.0, MT OFF, EQ flat.
- Done 2026-12-28: SrcStream (64-tap Blackman sinc, float) replaces
  SDL AudioStream everywhere. Measured 44.1->48 kHz sine error
  -97.6 dB @1 kHz, -96.7 dB @10 kHz, -76 dB @18 kHz; 48 kHz exact.

## Phase 2: Continuous tempo control

- Make tempo a continuously varying parameter of the stretcher instead
  of restarting it: feed input in small chunks with per-chunk output
  counts derived from the instantaneous tempo, the way the wrapper
  already schedules output.
- Pitch bend and fader rides with MT ON become smooth; position
  tracking stays sample-accurate by construction.
- Warm cache keyed by quantized tempo (e.g. 0.1% steps) with crossfade
  on claim, so Hot Cues stay instant while the fader moves.
- Done 2026-12-28: MT tempo changes no longer restart the stream;
  decode thread truncates rendered-ahead ring beyond ~1 s and
  re-renders at the new tempo, so changes land within ~1 s gapless.
- Acceptance: fader sweep -8% -> +8% over 4 s with no clicks, no
  position jump; beat-grid phase error stays within a few ms.

## Phase 3: Transient-aware hybrid stretch

The main quality step toward elastique / Pitch 'n Time territory.

- Detect transients on the decode thread (spectral flux or
  high-frequency energy onset, stereo-linked).
- Around each transient, crossfade to a short-window time-domain path
  (WSOLA-style overlap-add aligned to the onset) or reset the spectral
  phase at the onset; sustained material stays on Signalsmith.
- Alternative/complement: harmonic-percussive separation, percussive
  layer through short OLA, harmonic layer through the stretcher.
- CPU: detection is cheap; the second path only runs near onsets.
  Budget +10-20% of the stretch cost.
- Done 2026-12-28 (v1): onset detection (HF+broadband energy flux)
  in TimeStretcher, 30 ms original-attack grain overlaid at the
  mapped output position, gain 0.55 with exp decay. Synthetic kick
  loop onset ratio 5.92 -> 7.13 at +8%, 4.99 -> 5.09 at -8%.
  A/B wavs in workspace (ab-kick-*.wav). Device verdict pending.
- Acceptance: blind A/B on kick/clap/hat-heavy loops at +/-8% and
  +/-16%; attack peak timing within ~1 ms of the varispeed reference;
  no doubling on isolated hits.

## Phase 4: Multi-resolution refinement

- Split processing by band: longer windows for bass (phase coherence
  where club systems are unforgiving), shorter for highs.
  Either two Signalsmith instances behind a crossover, or a
  low-band phase-locked path.
- Watch crossover phase and CPU; this is the most expensive phase and
  only proceeds if Phase 0/3 numbers leave headroom.
- Acceptance: sub-bass sine + kick test shows no amplitude wobble at
  +/-16%; CPU still inside budget.
- Implemented 2026-12-28 as opt-in Settings toggle (default OFF):
  LR4 crossover 200 Hz, low 8192/2048, high 2048/1024. Host CPU
  +60% vs single path, sub-sine wobble not better than single, so
  it stays opt-in pending device A/B listening.

## Phase 5: Key shift / key sync readiness

- Signalsmith already supports pitch shifting; add semitone key shift
  with formant handling evaluated on vocals.
- Only after Phases 1-3; key shift quality depends on the same
  transient work.
- Done 2026-12-28: Function+stick Left/Right = -/+1 semitone
  (clamped +/-6), Function+R3 reset, KEY badge on deck, formant
  compensation on, warm cache key includes pitch. MT ON required.

## Phase 6: Output stage polish

- True-peak-aware soft limiting option for the club tuner chain.
- Optional 24-bit output path when the DAC supports it, keeping
  TPDF dither matched to the actual output depth.
- DAC Keep Alive levels re-verified against the final chain.
- Done 2026-12-28: 4x inter-sample true-peak detection with
  stereo-linked gain reduction to -1 dBTP ceiling (tanh safety kept);
  S32/24-bit output negotiated when the DAC supports it natively
  (log line shows format), 24-bit TPDF dither, keep-alive scaled.
  DAC Keep Alive LOW confirmed good on hardware 2026-12-28.

## Listening test protocol (every phase)

- Fixed corpus: techno kick loop, house vocal, breakbeat, pad/chord
  track, sub-heavy track; each at -16/-8/-4/+4/+8/+16% MT ON and
  +/-16% MT OFF.
- Compare against previous phase renders, level-matched, blind where
  practical. Judge: kick doubling, hat smearing, vocal warble,
  bass wobble, stereo image stability.
- A phase becomes default only if it wins or ties on the corpus and
  stays inside the CPU budget on hardware.

## Analysis direction (2026-12-28)

Automatic BPM detection is not a priority. Instead, tap tempo is
quantized against the track itself: each tap position snaps to the
nearest onset in the detail waveform (+/-90 ms), and when every tap in
the run snapped, BPM and grid phase come from the snapped positions,
removing human jitter and output latency from the estimate. Unsnapped
taps fall back to the timestamp median. Implemented 2026-12-28;
hardware feel still to be confirmed.

Low-risk work done while Phase 0 hardware numbers are pending
(2026-12-28): return-to-first-beat action (Function + Select),
TimeStretcher pitch-shift API with formant compensation (not wired to
UI), and tools/analyze_perf.py to summarize perf.log against the
35% render budget.

## Phase 0 baseline (2026-12-28, Trimui Brick Pro, FLAC 44.1 kHz)

- MT OFF: render_pct median 3.3-3.5% at -16/-8/+8/+16%.
- MT ON: render_pct median 17.2% (-16%), 17.8% (+6%), 18.3% (+16%);
  transient max 23.4%. Budget 35% leaves about 17 points of headroom,
  so Phase 1/2 and the Phase 3 transient layer (+10-20% of stretch
  cost, about +2-4 points) fit.
- Warm renders cost about 200 ms each MT OFF, about 750 ms each MT ON.
  Underruns in the log cluster in windows where warm renders and ring
  refill saturate the decode thread (cpu_wall_pct near 99%, ring
  empty): steady-state playback is not the bottleneck, seek/warm
  bursts are. Prioritize warm scheduling (defer/pace warm renders
  while the ring is low) before heavier DSP.

## ライブラリ連携（2026-12-29 追加）
- m3u8＋メタデータ（サイドカー）方式で、PC側の小さい編集アプリを提供する案
- 編集はPCアプリ、BrickDJPは読み込み専用。Rekordbox/Mixxx等のDB対応は見送り
- メタデータ項目候補: ホットキュー、メモリーキュー、BPM/グリッド、キー、コメント
- Audacityプラグイン案は見送り（Nyquist/VSTでは対話的キュー編集不可）。
  独自ミニアプリ（m3u8＋メタデータ編集）で進める方針（2026-12-29）
