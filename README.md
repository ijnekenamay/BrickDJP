# DJPlayer

CDJ-3000-style player software for a single TrimUI Brick Pro deck. The
product requirements and architecture are defined in:

- `docs/DJPLAYER_SPEC.md`
- `docs/DJPLAYER_UIUX_POLICY.md`
- `docs/TECHNICAL_ARCHITECTURE.md`

## Host foundation

Requirements:

- CMake 3.24 or newer
- A C++17 compiler

Configure, build, and test:

```sh
cmake -S . -B build -DDJPLAYER_WARNINGS_AS_ERRORS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The first target is deliberately platform-independent. SDL2, ALSA, decoders,
metadata, and time-stretch implementations are added behind platform
interfaces after their Phase 0 selection gates are satisfied.
