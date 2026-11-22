#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace djplayer::audio {

// Stream request for an output backend. The engine standard is 48kHz float32
// stereo; the backend is responsible for negotiating the device format and
// reporting what it actually opened (FMT-008, FMT-009, FMT-010).
struct AudioConfig {
    std::uint32_t sample_rate{48'000};
    std::uint16_t channel_count{2};
    std::uint16_t buffer_frames{256};
    std::string device{"default"};  // ALSA device name (e.g., "hw:0,0")
};

struct AudioDeviceInfo {
    std::string name{"none"};
    std::uint32_t sample_rate{0};
    std::uint16_t channel_count{0};
    std::uint16_t valid_bits{0};
    std::uint16_t buffer_frames{0};
    bool is_float{false};
};

// Render callback. It runs on the audio device thread and must obey ARC-001:
// no allocation, locks, file I/O, logging, exceptions or blocking calls.
// `interleaved` has `frames * channel_count` samples and is already owned by
// the backend; the callback writes every sample.
using AudioRenderCallback = void (*)(void* user,
                                     float* interleaved,
                                     std::size_t frames) noexcept;

class IAudioOutput {
public:
    virtual ~IAudioOutput() = default;

    virtual bool open(const AudioConfig& config) = 0;
    virtual void start() = 0;
    virtual void stop() noexcept = 0;
    [[nodiscard]] virtual AudioDeviceInfo info() const = 0;
    [[nodiscard]] virtual const char* lastError() const noexcept = 0;
};

}  // namespace djplayer::audio
