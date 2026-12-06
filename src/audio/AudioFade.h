#pragma once

#include <algorithm>
#include <cstdint>

namespace brickdjp {

// 2 ms at the 48 kHz output rate.
constexpr uint64_t kMicroFadeFrames = 96;

// Fade out just before loopOut and in just after loopIn so a sample-accurate
// loop wrap cannot create a step at either edge.
inline float loopBoundaryGain(double sourcePosition, uint64_t loopIn,
                              uint64_t loopOut, bool loopActive) {
    if (!loopActive || loopOut <= loopIn) return 1.0f;
    float gain = 1.0f;
    const double fade = static_cast<double>(kMicroFadeFrames);
    if (sourcePosition >= static_cast<double>(loopIn) &&
        sourcePosition < static_cast<double>(loopIn) + fade) {
        gain *= static_cast<float>((sourcePosition - static_cast<double>(loopIn)) / fade);
    }
    if (sourcePosition > static_cast<double>(loopOut) - fade &&
        sourcePosition < static_cast<double>(loopOut)) {
        gain *= static_cast<float>((static_cast<double>(loopOut) - sourcePosition) / fade);
    }
    return std::clamp(gain, 0.0f, 1.0f);
}

// Crossfade to the new audio after a seek/jump.
inline float seekFadeInGain(uint64_t remaining) {
    if (remaining >= kMicroFadeFrames) return 0.0f;
    return static_cast<float>(kMicroFadeFrames - remaining) /
           static_cast<float>(kMicroFadeFrames);
}

} // namespace brickdjp
