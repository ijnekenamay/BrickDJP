# Third-party manifest

The Phase 0-1 host foundation intentionally has minimal third-party runtime
dependencies. Dependencies will be added only after their version, source,
license, build options, linkage mode, and target-platform evidence are
recorded here.

| Project | Version / commit | License | Build options | Linkage | Status |
|---|---|---|---|---|---|
| CMake | Build prerequisite (3.24+) | BSD-3-Clause | N/A | Build tool | Required |
| C++ compiler | Toolchain-defined | Toolchain license | C++17 | Build tool | Required |
| SDL2 | 2.32.x (Host: 2.32.10) | zlib | Audio/Events/Renderer | Dynamic | Host simulator / fallback audio backend |
| minimp3 | master (2024) | CC0-1.0 | MINIMP3_NO_SIMD, MINIMP3_NONSTANDARD_BUT_LOGICAL | Header-only | MP3 decoding |
| dr_flac | master (2024) | MIT | DR_FLAC_IMPLEMENTATION | Header-only | FLAC decoding |
| dr_mp3 | master (2024) | MIT | DR_MP3_IMPLEMENTATION | Header-only | MP3 decoding (alt) |

Candidate dependencies tracked by the Phase 0 plan:

- ALSA: target audio backend
- FFmpeg: audio decoding
- TagLib: metadata
- GoogleTest or Catch2: test framework
- SoundTouch/Rubber Band: time-stretch benchmark
- KissFFT: analysis primitive
