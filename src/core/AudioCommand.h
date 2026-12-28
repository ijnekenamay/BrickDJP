#pragma once

#include <cstdint>

namespace brickdjp {

enum class AudioCommandType : uint8_t {
    SetPlaying,
    Seek,
    SetRate,
    SetLoop
};

struct AudioCommand {
    AudioCommandType type = AudioCommandType::SetPlaying;
    uint64_t position = 0;
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    float rate = 1.0f;
    bool flag = false;
    float stretchRate = 1.0f;
    uint32_t queuedAtMs = 0;
};

} // namespace brickdjp
